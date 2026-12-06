#!/usr/bin/env python3
"""Flight Radar 지도 타일 만들기: 공항 주변 래스터 타일을 받아 SD 카드용 RGB565 raw 로 변환한다.

결과 (SD 카드 루트에 tiles/ 폴더로 복사):
    <out>/{z}/{x}/{y}.bin      256x256 RGB565 little-endian, 헤더 없음 (131,072 바이트)
    <out>/attribution.txt      첫 줄이 지도 화면의 저작권 표기로 쓰인다

타일 제공자는 직접 고른다. 사전 다운로드(오프라인 저장)를 허용하는 제공자와 요금제를 쓰고,
그 약관과 저작권 표기를 따른다. OpenStreetMap 공식 타일 서버(tile.openstreetmap.org)는
사용 정책상 대량 다운로드를 금지하므로 이 스크립트가 거부한다.

타일 원본은 둘 중 하나:
    --src-dir  PC 에서 직접 만든 XYZ 타일 폴더 ({z}/{x}/{y}.png, 예: QGIS "Generate XYZ tiles (Directory)")
    --url      사전 다운로드를 허용하는 타일 서버의 URL 템플릿
자세한 절차: docs/03-map-tiles.md

예:
    python tools/make_tiles.py RKSI --dry-run --out F:\\tiles          # 장수, 용량, 줌별 QGIS 범위
    python tools/make_tiles.py RKSI --out F:\\tiles --src-dir D:\\qgis_tiles \\
        --attribution "(c) OpenStreetMap contributors"
    python tools/make_tiles.py RKSI --zoom 6-12 --radius-km 150 --out F:\\tiles \\
        --url "https://example-tiles.com/dark/{z}/{x}/{y}.png?key={key}" \\
        --attribution "(c) Example Maps (c) OpenStreetMap contributors"
    API 키는 --key 또는 환경 변수 TILE_API_KEY 로 준다 (명령 기록에 남기지 않으려면 환경 변수).

필요: Python 3.8+, Pillow (pip install pillow)
"""

import argparse
import math
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AIRPORTS_TSV = os.path.join(ROOT, "assets", "airports.tsv")
TILE = 256
TILE_BYTES = TILE * TILE * 2
MAX_LAT = 85.0511287798066
EARTH_R_KM = 6371.0088
BLOCKED_HOSTS = ("tile.openstreetmap.org",)
DEFAULT_UA = "flight-radar-tile-tool/1.0 (personal offline map for an ESP32 display)"


def find_airport(code):
    """assets/airports.tsv 에서 ICAO 또는 IATA 코드로 (lat, lon, 이름)을 찾는다."""
    code = code.strip().upper()
    with open(AIRPORTS_TSV, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#"):
                continue
            cols = line.rstrip("\n").split("\t")
            if len(cols) >= 8 and code in (cols[0], cols[1]):
                return float(cols[2]), float(cols[3]), "%s %s" % (cols[0], cols[7])
    return None


def lon_to_tile_x(lon, z):
    return (lon + 180.0) / 360.0 * (1 << z)


def lat_to_tile_y(lat, z):
    lat = max(-MAX_LAT, min(MAX_LAT, lat))
    r = math.radians(lat)
    return (1.0 - math.log(math.tan(r) + 1.0 / math.cos(r)) / math.pi) / 2.0 * (1 << z)


def tile_range(lat, lon, radius_km, z):
    """중심에서 radius_km 정사각형을 덮는 타일 (x0, x1, y0, y1), 양 끝 포함.
    낮은 줌에서도 공항을 가운데 둔 화면(800x480) 하나는 채우도록 반경을 넓힌다."""
    km_per_px = 2 * math.pi * EARTH_R_KM * math.cos(math.radians(lat)) / (TILE * (1 << z))
    radius_km = max(radius_km, 400 * km_per_px)
    dlat = math.degrees(radius_km / EARTH_R_KM)
    dlon = math.degrees(radius_km / (EARTH_R_KM * max(math.cos(math.radians(lat)), 0.01)))
    n = 1 << z
    x0 = int(math.floor(lon_to_tile_x(max(-180.0, lon - dlon), z)))
    x1 = int(math.floor(lon_to_tile_x(min(180.0, lon + dlon), z)))
    y0 = int(math.floor(lat_to_tile_y(lat + dlat, z)))
    y1 = int(math.floor(lat_to_tile_y(lat - dlat, z)))
    clamp = lambda v: max(0, min(n - 1, v))
    return clamp(x0), clamp(x1), clamp(y0), clamp(y1)


def parse_zoom(text):
    parts = text.split("-")
    lo, hi = int(parts[0]), int(parts[-1])
    if not (0 <= lo <= hi <= 18):
        raise argparse.ArgumentTypeError("zoom range must be within 0-18, e.g. 6-12")
    return lo, hi


def to_rgb565(png_bytes, brightness, saturation, contrast):
    """PNG/JPEG 바이트 → 256x256 RGB565 LE raw. 투명 부분은 검정 위에 합성."""
    import io
    from PIL import Image, ImageEnhance

    im = Image.open(io.BytesIO(png_bytes))
    im = im.convert("RGBA")
    bg = Image.new("RGBA", im.size, (0, 0, 0, 255))
    im = Image.alpha_composite(bg, im).convert("RGB")
    if im.size != (TILE, TILE):          # @2x(512) 타일 등
        im = im.resize((TILE, TILE), Image.LANCZOS)
    if saturation != 1.0:
        im = ImageEnhance.Color(im).enhance(saturation)
    if contrast != 1.0:
        im = ImageEnhance.Contrast(im).enhance(contrast)
    if brightness != 1.0:
        im = ImageEnhance.Brightness(im).enhance(brightness)

    rgb = im.tobytes()
    out = bytearray(TILE_BYTES)
    j = 0
    for i in range(0, len(rgb), 3):
        v = ((rgb[i] & 0xF8) << 8) | ((rgb[i + 1] & 0xFC) << 3) | (rgb[i + 2] >> 3)
        out[j] = v & 0xFF
        out[j + 1] = v >> 8
        j += 2
    return bytes(out)


def tile_bounds(x0, x1, y0, y1, z):
    """타일 범위 → (west, east, south, north) 도. QGIS 범위 입력용."""
    n = 2 ** z
    def lat(y):
        return math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * y / n))))
    return x0 / n * 360.0 - 180.0, (x1 + 1) / n * 360.0 - 180.0, lat(y1 + 1), lat(y0)


SRC_EXTS = (".png", ".jpg", ".jpeg", ".webp")


def read_local(src_dir, z, x, y):
    """로컬 XYZ 폴더에서 타일 1장. 없으면 None."""
    for ext in SRC_EXTS:
        path = os.path.join(src_dir, str(z), str(x), "%d%s" % (y, ext))
        if os.path.isfile(path):
            with open(path, "rb") as f:
                return f.read()
    return None


class FetchError(Exception):
    pass


def fetch(url, user_agent, retries=4):
    """타일 1장을 받는다. 429/5xx 는 지수 백오프로 재시도, 401/403 은 즉시 중단."""
    delay = 2.0
    for attempt in range(retries + 1):
        req = urllib.request.Request(url, headers={"User-Agent": user_agent, "Accept": "image/*"})
        try:
            with urllib.request.urlopen(req, timeout=30) as resp:
                return resp.status, resp.read()
        except urllib.error.HTTPError as e:
            if e.code in (401, 403):
                raise FetchError("HTTP %d: access denied (check the API key and plan)" % e.code)
            if e.code == 404:
                return 404, b""
            if e.code == 429 or e.code >= 500:
                if attempt == retries:
                    raise FetchError("HTTP %d after %d retries" % (e.code, retries))
                retry_after = e.headers.get("Retry-After")
                wait = float(retry_after) if retry_after and retry_after.isdigit() else delay
                print("  HTTP %d, waiting %.0fs" % (e.code, wait), flush=True)
                time.sleep(wait)
                delay = min(delay * 2, 120.0)
                continue
            raise FetchError("HTTP %d" % e.code)
        except (urllib.error.URLError, TimeoutError, ConnectionError) as e:
            if attempt == retries:
                raise FetchError("network error: %s" % e)
            time.sleep(delay)
            delay = min(delay * 2, 120.0)
    raise FetchError("unreachable")


def main():
    ap = argparse.ArgumentParser(description="Download map tiles around an airport and convert them to "
                                             "RGB565 raw files for the Flight Radar SD card.")
    ap.add_argument("airport", nargs="?", help="ICAO or IATA code looked up in assets/airports.tsv")
    ap.add_argument("--lat", type=float, help="center latitude (instead of an airport code)")
    ap.add_argument("--lon", type=float, help="center longitude (instead of an airport code)")
    ap.add_argument("--zoom", type=parse_zoom, default=(6, 12), help="zoom range, default 6-12")
    ap.add_argument("--radius-km", type=float, default=150.0, help="half width of the area, default 150 km")
    ap.add_argument("--out", required=True, help="output folder; copy it to the SD card as /tiles")
    ap.add_argument("--src-dir", help="local XYZ tile folder {z}/{x}/{y}.png (e.g. rendered with QGIS) "
                                      "instead of --url")
    ap.add_argument("--url", default=os.environ.get("TILE_URL"),
                    help="tile URL template with {z} {x} {y} and optional {key} (env TILE_URL)")
    ap.add_argument("--key", default=os.environ.get("TILE_API_KEY", ""),
                    help="API key substituted for {key} (env TILE_API_KEY)")
    ap.add_argument("--attribution", default=os.environ.get("TILE_ATTRIBUTION"),
                    help="copyright text shown on the map, as the provider requires (env TILE_ATTRIBUTION)")
    ap.add_argument("--delay", type=float, default=0.2, help="seconds between requests, default 0.2")
    ap.add_argument("--user-agent", default=DEFAULT_UA, help="HTTP User-Agent")
    ap.add_argument("--brightness", type=float, default=1.0, help="brightness factor, e.g. 0.8 to darken")
    ap.add_argument("--saturation", type=float, default=1.0, help="saturation factor, e.g. 0.5")
    ap.add_argument("--contrast", type=float, default=1.0, help="contrast factor")
    ap.add_argument("--max-tiles", type=int, default=5000,
                    help="refuse to run if more tiles than this would be downloaded, default 5000")
    ap.add_argument("--dry-run", action="store_true", help="only print the tile count and size")
    args = ap.parse_args()

    if args.airport:
        found = find_airport(args.airport)
        if not found:
            sys.exit("airport %s not found in %s" % (args.airport, AIRPORTS_TSV))
        lat, lon, label = found
    elif args.lat is not None and args.lon is not None:
        lat, lon, label = args.lat, args.lon, "%.4f,%.4f" % (args.lat, args.lon)
    else:
        sys.exit("give an airport code or --lat and --lon")
    if not (-MAX_LAT < lat < MAX_LAT and -180.0 <= lon <= 180.0):
        sys.exit("center out of range")
    if not (0 < args.radius_km <= 1000):
        sys.exit("--radius-km must be within 0-1000")
    if args.delay < 0.05:
        sys.exit("--delay below 0.05 s is not allowed (be polite to the tile server)")

    jobs = []
    for z in range(args.zoom[0], args.zoom[1] + 1):
        x0, x1, y0, y1 = tile_range(lat, lon, args.radius_km, z)
        print("zoom %2d: x %d-%d, y %d-%d (%d tiles)" % (z, x0, x1, y0, y1, (x1 - x0 + 1) * (y1 - y0 + 1)))
        if args.dry_run:
            w, e, s, n = tile_bounds(x0, x1, y0, y1, z)
            print("         QGIS extent: %.5f,%.5f,%.5f,%.5f [EPSG:4326]" % (w, e, s, n))
        jobs += [(z, x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)]
    todo = [j for j in jobs if not os.path.isfile(os.path.join(args.out, *map(str, j[:2]), "%d.bin" % j[2]))]
    print("%s: %d tiles, %d to download, %.0f MB on the SD card"
          % (label, len(jobs), len(todo), len(jobs) * TILE_BYTES / 1048576.0))
    if args.dry_run:
        return
    if args.src_dir:
        if not os.path.isdir(args.src_dir):
            sys.exit("--src-dir %s is not a folder" % args.src_dir)
        args.url = None   # 로컬 폴더가 우선 (TILE_URL 환경 변수가 있어도 쓰지 않음)
    else:
        if len(todo) > args.max_tiles:
            sys.exit("%d tiles exceed --max-tiles %d; reduce --radius-km or --zoom, or raise the limit "
                     "if your provider's terms allow it" % (len(todo), args.max_tiles))
        if not args.url:
            sys.exit("--src-dir (local tiles) or --url (or TILE_URL) is required")
        host = (urllib.parse.urlsplit(args.url.replace("{", "").replace("}", "")).hostname or "").lower()
        if any(host == h or host.endswith("." + h) for h in BLOCKED_HOSTS):
            sys.exit("%s does not allow bulk downloading (OSM tile usage policy); use a provider that permits "
                     "offline use" % host)
        if not all(k in args.url for k in ("{z}", "{x}", "{y}")):
            sys.exit("--url must contain {z}, {x} and {y}")
        if "{key}" in args.url and not args.key:
            sys.exit("the URL needs {key}: give --key or set TILE_API_KEY")
    if not args.attribution:
        sys.exit("--attribution (or TILE_ATTRIBUTION) is required: the map screen must show the provider's "
                 "copyright notice")
    try:
        import PIL  # noqa: F401
    except ImportError:
        sys.exit("Pillow is required: pip install pillow")

    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "attribution.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write(args.attribution.strip() + "\n")

    done = missing = 0
    started = time.time()
    for z, x, y in todo:
        if args.src_dir:
            body = read_local(args.src_dir, z, x, y)
            status = 404 if body is None else 200
        else:
            url = args.url.replace("{z}", str(z)).replace("{x}", str(x)).replace("{y}", str(y))
            url = url.replace("{key}", urllib.parse.quote(args.key, safe=""))
            try:
                status, body = fetch(url, args.user_agent)
            except FetchError as e:
                sys.exit("tile %d/%d/%d: %s (%d tiles saved, run again to resume)" % (z, x, y, e, done))
        if status == 404 or not body:
            missing += 1          # 바다 등 타일이 없는 곳: 기기에서 격자로 그린다
        else:
            try:
                raw = to_rgb565(body, args.brightness, args.saturation, args.contrast)
            except Exception as e:  # Pillow 가 못 읽는 응답 (HTML 오류 페이지 등)
                sys.exit("tile %d/%d/%d: not an image (%s)" % (z, x, y, e))
            folder = os.path.join(args.out, str(z), str(x))
            os.makedirs(folder, exist_ok=True)
            path = os.path.join(folder, "%d.bin" % y)
            with open(path + ".tmp", "wb") as f:
                f.write(raw)
            os.replace(path + ".tmp", path)
            done += 1
        n = done + missing
        if n % 25 == 0 or n == len(todo):
            eta = (time.time() - started) / n * (len(todo) - n)
            print("  %d/%d (%d missing), about %.0f s left" % (n, len(todo), missing, eta), flush=True)
        if not args.src_dir:
            time.sleep(args.delay)   # 타일 서버에 부담을 주지 않도록

    print("done: %d saved, %d missing. Copy %s to the SD card as /tiles." % (done, missing, args.out))


if __name__ == "__main__":
    main()
