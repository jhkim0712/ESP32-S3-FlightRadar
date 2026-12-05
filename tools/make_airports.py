#!/usr/bin/env python3
"""OurAirports 데이터로 기기용 공항 표(assets/airports.tsv)를 만든다.

OurAirports(https://ourairports.com/data/) 데이터는 퍼블릭 도메인이다.
airports.csv 와 runways.csv 를 내려받아(또는 --airports/--runways 로 받은 파일을 지정)
대형·중형 공항과 정기편·IATA 코드가 모두 있는 소형 공항만 골라, 펌웨어(components/services/airport_db.c)가
읽는 탭 구분 형식으로 저장한다. 결과 파일은 LittleFS 이미지(storage 파티션)에 들어간다.

  python tools/make_airports.py                      # 내려받아 assets/airports.tsv 생성
  python tools/make_airports.py --airports a.csv --runways r.csv --out assets/airports.tsv

외부 패키지 없이 표준 라이브러리만 사용한다.
"""

import argparse
import csv
import io
import sys
import urllib.request

BASE = "https://davidmegginson.github.io/ourairports-data/"
USER_AGENT = "flight-radar-make-airports/1.0"
LINE_MAX = 2047          # 펌웨어 AIRPORT_DB_LINE_MAX(2048) - 1
NAME_MAX = 63            # airport_t.name
CITY_MAX = 39            # airport_t.city


def fetch(url: str) -> str:
    print(f"download {url}", file=sys.stderr)
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=120) as r:
        return r.read().decode("utf-8")


def read(path_or_url: str) -> list:
    if path_or_url.startswith("http"):
        text = fetch(path_or_url)
    else:
        with open(path_or_url, encoding="utf-8", newline="") as f:
            text = f.read()
    return list(csv.DictReader(io.StringIO(text)))


def clean(s: str, limit: int) -> str:
    """탭·줄바꿈 제거, UTF-8 바이트 기준으로 자른다 (문자 중간에서 자르지 않음)."""
    s = " ".join((s or "").replace("\t", " ").split())
    b = s.encode("utf-8")
    if len(b) <= limit:
        return s
    return b[:limit].decode("utf-8", errors="ignore").rstrip()


def num(s: str, digits: int) -> str:
    """숫자면 소수 digits 자리까지 (뒤 0 제거), 아니면 빈 값."""
    try:
        v = float(s)
    except (TypeError, ValueError):
        return ""
    out = f"{v:.{digits}f}"
    if "." in out:
        out = out.rstrip("0").rstrip(".")
    return out


def code_ok(s: str, n: int) -> bool:
    return len(s) == n and s.isascii() and s.isalnum()


def icao_of(a: dict) -> str:
    for key in ("icao_code", "gps_code", "ident"):
        v = (a.get(key) or "").strip().upper()
        if code_ok(v, 4) and v.isalpha():
            return v
    return ""


def wanted(a: dict) -> bool:
    t = a.get("type", "")
    if t in ("large_airport", "medium_airport"):
        return True
    iata = (a.get("iata_code") or "").strip()
    return t == "small_airport" and a.get("scheduled_service") == "yes" and code_ok(iata, 3)


def runway_field(rows: list) -> str:
    parts = []
    for r in rows:
        if r.get("closed") == "1":
            continue
        le = [clean(r.get("le_ident"), 4), num(r.get("le_latitude_deg"), 5), num(r.get("le_longitude_deg"), 5),
              num(r.get("le_heading_degT"), 1)]
        he = [clean(r.get("he_ident"), 4), num(r.get("he_latitude_deg"), 5), num(r.get("he_longitude_deg"), 5),
              num(r.get("he_heading_degT"), 1)]
        if not (le[1] and le[2]) and not (he[1] and he[2]):
            continue   # 좌표가 없으면 그릴 수 없다
        fields = le + he + [num(r.get("length_ft"), 0)]
        if any("," in f or ";" in f for f in fields):
            continue
        parts.append(",".join(fields))
    return ";".join(parts)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--airports", default=BASE + "airports.csv", help="airports.csv 경로 또는 URL")
    ap.add_argument("--runways", default=BASE + "runways.csv", help="runways.csv 경로 또는 URL")
    ap.add_argument("--out", default="assets/airports.tsv")
    args = ap.parse_args()

    airports = read(args.airports)
    runways = read(args.runways)
    by_ident = {}
    for r in runways:
        by_ident.setdefault(r.get("airport_ident", ""), []).append(r)

    lines, seen = [], set()
    for a in airports:
        if not wanted(a):
            continue
        icao = icao_of(a)
        iata = (a.get("iata_code") or "").strip().upper()
        iata = iata if code_ok(iata, 3) else ""
        if not icao and not iata:
            continue
        lat, lon = num(a.get("latitude_deg"), 6), num(a.get("longitude_deg"), 6)
        if not lat or not lon:
            continue
        key = icao or iata
        if key in seen:
            continue
        seen.add(key)
        cols = [icao, iata, lat, lon, num(a.get("elevation_ft"), 0), clean(a.get("iso_country"), 2),
                clean(a.get("municipality"), CITY_MAX), clean(a.get("name"), NAME_MAX),
                runway_field(by_ident.get(a.get("ident", ""), []))]
        line = "\t".join(cols)
        if len(line.encode("utf-8")) > LINE_MAX:
            cols[8] = cols[8][: cols[8].rfind(";", 0, LINE_MAX - len("\t".join(cols[:8])) - 1)]
            line = "\t".join(cols)
        lines.append(({"large_airport": 0, "medium_airport": 1}.get(a.get("type"), 2), line))

    # 대형 공항이 앞에 오도록: 조회는 처음부터 순서대로 읽으므로 자주 쓰는 공항을 빨리 찾는다
    lines = [line for _, line in sorted(lines, key=lambda t: t[0])]

    header = ("# Flight Radar airport table, generated by tools/make_airports.py\n"
              "# Source: OurAirports (https://ourairports.com/data/), public domain\n"
              "# ICAO\tIATA\tlat\tlon\televation_ft\tcountry\tcity\tname\t"
              "runways(le_ident,le_lat,le_lon,le_hdg,he_ident,he_lat,he_lon,he_hdg,length_ft;...)\n")
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
        f.write("\n".join(lines))
        f.write("\n")
    size = sum(len(l.encode("utf-8")) + 1 for l in lines) + len(header.encode("utf-8"))
    print(f"{len(lines)} airports, {size / 1024:.0f} KB -> {args.out}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
