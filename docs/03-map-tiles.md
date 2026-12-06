# 지도 타일 만들기 (PC)

기기는 지도를 인터넷에서 받지 않고 **microSD 카드에 미리 넣어 둔 타일**만 그립니다.
이 문서는 PC 에서 타일을 만들어 SD 카드에 넣는 방법을 처음부터 끝까지 설명합니다.
타일이 없어도 기기는 정상 동작하며, 지도 자리에 회색 격자와 위경도선을 그립니다.

```
 ① 타일 원본 (PNG)              ② tools/make_tiles.py           ③ microSD (FAT32)
 ─────────────────────         ──────────────────────          ─────────────────────
 A. QGIS 로 직접 그림   ──┐                                     tiles/
    (D:\qgis_tiles)       ├──►  공항 주변 범위만 골라           ├─ attribution.txt
 B. 오프라인 사용을       │     RGB565 로 변환          ──►     ├─ 6/52/23.bin
    허용하는 타일 서비스 ──┘     (D:\sd_tiles)                   ├─ ...
                                                                 └─ 12/3506/1606.bin
```

## 1. 어떤 방법을 쓸까

| 방법 | 비용 | 약관 | 난이도 | 추천 |
|---|---|---|---|---|
| **A. QGIS 로 OpenStreetMap 데이터를 직접 그리기** | 무료 | 문제 없음 (ODbL: 출처 표기만 하면 됨) | 중간 (처음 30–60분) | **개인용으로 권장** |
| B. 오프라인 다운로드를 허용하는 유료 타일 서비스 | 유료 | 요금제가 대량 다운로드를 허용해야 함 | 쉬움 | 예쁜 지도 스타일이 꼭 필요할 때 |
| C. 타일 없이 사용 | 없음 | — | — | 지도 배경 없이 격자만 |

**쓰면 안 되는 것**
- OpenStreetMap 공식 타일 서버(`tile.openstreetmap.org`): [타일 사용 정책](https://operations.osmfoundation.org/policies/tiles/)이
  대량 사전 다운로드를 금지합니다. `make_tiles.py` 도 이 주소는 거부합니다.
- Google·Naver·Kakao 등 웹 지도 화면을 긁어 오는 방식, 비공개 타일 주소.
- 무료 요금제의 상용 타일 API 를 대량으로 받는 것. 2026-12 확인 기준:
  - [MapTiler Cloud 약관](https://www.maptiler.com/terms/cloud/): 서면 합의 없이 대량 다운로드와 서비스 밖으로의 내보내기 금지
  - [Stadia Maps 약관](https://stadiamaps.com/terms-of-service/): 서버 쪽 캐시·대량 다운로드 금지 (모바일 앱 오프라인 캐시 100MB 예외만 있음)
  - [Thunderforest](https://www.thunderforest.com/terms/): 대량 다운로드는 Small Business 이상 유료 요금제에서만
    ([요금표](https://www.thunderforest.com/pricing/))

약관은 바뀔 수 있으니 B 방법을 쓰기 전에 반드시 다시 확인하세요.

## 2. 준비

### 2.1 Python 과 Pillow
`make_tiles.py` 는 Python 3.8 이상과 이미지 라이브러리 Pillow 가 필요합니다.
1. [python.org](https://www.python.org/downloads/) 에서 Python 3 을 설치합니다. 설치 첫 화면에서 **"Add python.exe to PATH"** 를 체크합니다.
2. PowerShell 에서:
   ```powershell
   py -m pip install pillow
   py -c "import PIL; print(PIL.__version__)"      # 버전이 나오면 준비 완료
   ```
> ESP-IDF 의 Python(`C:\Espressif\tools\python\...\venv`)에는 패키지를 설치하지 마세요. 빌드 환경이 바뀔 수 있습니다.
> 아래 명령은 모두 저장소 폴더(예: `D:\Projects\ESP32-S3-FlightRadar`)에서 실행합니다.

### 2.2 microSD 카드
- **FAT32** 로 포맷합니다 (exFAT·NTFS 는 읽지 못함). Windows 탐색기는 32GB 이하 카드만 FAT32 로 포맷할 수 있으므로
  **32GB 이하 카드**가 편합니다. 공항 하나에 약 300MB 면 충분합니다.
- 카드는 부팅할 때만 인식합니다. 카드를 넣거나 바꾼 뒤에는 기기를 다시 켭니다.

## 3. 범위와 용량 확인 (`--dry-run`)

먼저 어떤 타일이 몇 장 필요한지 봅니다. 공항 코드는 기기에 들어 있는 공항 표(`assets/airports.tsv`)에서 찾습니다.
```powershell
py tools\make_tiles.py RKSI --dry-run --out D:\sd_tiles
```
```
zoom  6: x 52-56, y 23-26 (20 tiles)
         QGIS extent: 112.50000,140.62500,27.05913,45.08904 [EPSG:4326]
zoom  7: x 107-110, y 48-51 (16 tiles)
         QGIS extent: 120.93750,132.18750,31.95216,40.97990 [EPSG:4326]
zoom  8: x 216-219, y 97-100 (16 tiles)
         QGIS extent: 123.75000,129.37500,35.46067,39.90974 [EPSG:4326]
zoom  9: x 433-438, y 196-200 (30 tiles)
         QGIS extent: 124.45312,128.67188,36.03133,38.82259 [EPSG:4326]
zoom 10: x 866-876, y 392-401 (110 tiles)
         ...
zoom 12: x 3467-3506, y 1568-1606 (1560 tiles)
         QGIS extent: 124.71680,128.23242,36.10238,38.82259 [EPSG:4326]
RKSI Incheon International Airport: 2172 tiles, 2172 to download, 272 MB on the SD card
```

| 옵션 | 기본값 | 뜻 |
|---|---|---|
| `RKSI` (또는 `ICN`) | — | 중심 공항. 표에 없는 곳은 `--lat 37.46 --lon 126.44` |
| `--zoom 6-12` | 6-12 | 만들 줌 범위. 기기는 6–12 만 씁니다. 줌 9 가 기본 화면(공항 주변 약 ±80km) |
| `--radius-km 150` | 150 | 중심에서 이 거리까지. 낮은 줌은 화면 한 장(800x480)을 채우도록 자동으로 넓힙니다 |
| `--out` | (필수) | 결과 폴더. 나중에 SD 카드의 `tiles` 폴더가 됩니다 |

용량은 줌이 하나 오를 때마다 약 4배입니다. 줌 12 가 전체의 70% 이상이므로 줄이고 싶으면 `--zoom 6-11`(약 70MB) 이나
`--radius-km 80` 을 씁니다. `QGIS extent` 줄은 방법 A 에서 그대로 복사해 씁니다.

## 4. 방법 A: QGIS 로 직접 그리기 (권장)

OpenStreetMap **데이터**(지도 이미지가 아님)를 받아 QGIS 에서 어두운 스타일로 칠한 뒤, QGIS 의 타일 생성 도구로 PNG 타일을 만듭니다.
OSM 데이터는 [ODbL](https://www.openstreetmap.org/copyright) 이라 "(c) OpenStreetMap contributors" 를 표시하면 자유롭게 쓸 수 있습니다.

### 4.1 QGIS 설치
[qgis.org](https://qgis.org/download/) 에서 **QGIS LTR**(장기 지원판) Windows 설치 파일을 받아 설치합니다.

### 4.2 데이터 받기 (한 번만)
작업 폴더(예: `D:\mapdata`)에 받아 압축을 풉니다.

| 데이터 | 받는 곳 | 파일 | 쓰는 레이어 | 라이선스 |
|---|---|---|---|---|
| 육지 (해안선) | [osmdata.openstreetmap.de › Land polygons](https://osmdata.openstreetmap.de/data/land-polygons.html) | `land-polygons-split-4326.zip` (WGS84, 수백 MB) | `land_polygons.shp` | ODbL |
| 도로·물·지명 | [Geofabrik › Asia › South Korea](https://download.geofabrik.de/asia/south-korea.html) (다른 나라는 해당 지역) | `south-korea-latest-free.shp.zip` | 아래 표 | ODbL |
| 국경선 (낮은 줌) | [Natural Earth › 10m Cultural](https://www.naturalearthdata.com/downloads/10m-cultural-vectors/) | `ne_10m_admin_0_boundary_lines_land.zip` | 같은 이름 `.shp` | 퍼블릭 도메인 |

Geofabrik 묶음에서 쓰는 레이어 (나머지는 넣지 않아도 됩니다. 특히 `buildings` 는 크고 느립니다):

| 레이어 | 내용 |
|---|---|
| `gis_osm_water_a_free_1.shp` | 호수·저수지·넓은 강 |
| `gis_osm_waterways_free_1.shp` | 하천 (선) |
| `gis_osm_landuse_a_free_1.shp` | 토지 이용 (선택: 도시 지역만 살짝 밝게) |
| `gis_osm_roads_free_1.shp` | 도로 (`fclass` 열: motorway, trunk, primary, secondary …) |
| `gis_osm_railways_free_1.shp` | 철도 |
| `gis_osm_places_free_1.shp` | 지명 (`fclass`: city, town, village …, `name` 열) |

> 공항 주변 150km 가 다른 나라에 걸치면(예: 부산 → 일본) 그 나라의 Geofabrik 파일도 함께 넣습니다.
> 바다는 OSM 에 면으로 없어서, **배경색 = 바다색**, 육지 레이어를 그 위에 칠하는 방식으로 그립니다.

### 4.3 프로젝트 만들기
1. QGIS 실행 → **프로젝트 › 새 프로젝트**.
2. **레이어 › 레이어 추가 › 벡터 레이어 추가** 로 위 `.shp` 파일들을 추가합니다. 아래에서 위 순서로 그려지므로 레이어 패널 순서를 맞춥니다:
   ```
   (위)  places          지명
         railways        철도
         roads           도로
         admin_0 boundary 국경선
         waterways       하천
         water_a         호수
         landuse         (선택)
   (아래) land_polygons   육지
   ```
3. **프로젝트 › 속성 › 좌표계(CRS)** 를 `EPSG:3857` (WGS 84 / Pseudo-Mercator) 로 둡니다 (미리보기가 기기 화면과 같아짐).
4. **프로젝트 › 속성 › 일반 › 배경색** 을 바다색 `#0B1220` 으로 둡니다.
5. 레이어가 많아 느리면 **보기 › 패널 › 레이어 스타일링** 으로 작업하고, 확인할 때만 공항 근처로 확대합니다.

### 4.4 어두운 스타일 칠하기
각 레이어에서 **속성(더블클릭) › 심볼(Symbology)**. 항공기 아이콘(초록·노랑·파랑·빨강)이 잘 보이도록 어둡고 채도가 낮은 색을 씁니다.

| 레이어 | 심볼 | 색 / 굵기 | 표시 조건 |
|---|---|---|---|
| land_polygons | 단일 심볼, 채우기 | 채우기 `#161D26`, 테두리 없음(No Pen) | 항상 |
| landuse (선택) | 규칙 기반: `"fclass" IN ('residential','commercial','industrial','retail')` | 채우기 `#1B232E`, 테두리 없음 | 항상 |
| water_a | 단일 심볼, 채우기 | 채우기 `#0E1A2B`, 테두리 없음 | 항상 |
| waterways | 규칙 기반: `"fclass" = 'river'` | 선 `#0E1A2B`, 0.6 mm | 축척 1:500,000 보다 확대했을 때 |
| admin_0 boundary | 단일 심볼, 선 | `#4A5566`, 0.4 mm, 점선 | 항상 |
| roads | 규칙 기반 (아래) | | |
| railways | 단일 심볼, 선 | `#2B333E`, 0.3 mm | 1:500,000 보다 확대 |
| places | 심볼 없음(투명) + 라벨 (아래) | | |

도로는 **규칙 기반(Rule-based)** 으로 큰 길만 남기고 줌에 따라 늘립니다 (규칙 편집 창의 "축척 범위" 사용):

| 규칙 (필터) | 색 | 굵기 | 축척 범위 |
|---|---|---|---|
| `"fclass" IN ('motorway','trunk')` | `#3B4757` | 0.7 mm | 항상 |
| `"fclass" IN ('primary')` | `#323C49` | 0.5 mm | 1:2,000,000 보다 확대 |
| `"fclass" IN ('secondary')` | `#2A323D` | 0.35 mm | 1:500,000 보다 확대 |
| `"fclass" IN ('tertiary')` | `#252C36` | 0.25 mm | 1:250,000 보다 확대 |

지명 라벨: places 레이어 **속성 › 라벨 › 단일 라벨**, 값 `name`
- 글꼴 **Malgun Gothic**(맑은 고딕, 한글이 깨지지 않음), 9pt, 색 `#8B949E`
- **버퍼** 탭: 켜기, 0.8 mm, 색 `#0B1220`
- 규칙 기반 라벨로 `"fclass" IN ('city')` 는 항상, `'town'` 은 1:1,000,000 보다 확대, `'village'` 는 1:250,000 보다 확대

참고: 타일 도구(DPI 96) 기준으로 줌과 축척은 대략 다음과 같습니다 (위도 37° 근처).

| 줌 | 6 | 7 | 8 | 9 | 10 | 11 | 12 |
|---|---|---|---|---|---|---|---|
| 축척 | 1:7,000,000 | 1:3,500,000 | 1:1,750,000 | 1:900,000 | 1:440,000 | 1:220,000 | 1:110,000 |

공항 활주로와 공항 마커는 기기가 직접 그리므로 지도에 넣지 않아도 됩니다.
스타일이 마음에 들면 **프로젝트 › 저장** 해 둡니다 (다른 공항을 만들 때 다시 씀).

### 4.5 PNG 타일 만들기
**처리(Processing) › 툴박스** 를 열고 검색창에 `XYZ` → **래스터 도구 › Generate XYZ tiles (Directory)** (한국어 UI 에서는 번역된 이름. MBTiles 가 아니라 Directory 쪽을 고릅니다).
한 번 실행에 범위가 하나만 들어가므로 **두 번** 실행합니다. 낮은 줌의 넓은 범위로 줌 12 까지 만들면 타일이 수십만 장이 되기 때문입니다.

| 항목 | 1차 실행 | 2차 실행 |
|---|---|---|
| Extent (범위) | dry-run 의 **zoom 6** 줄 `QGIS extent` 값을 붙여넣기 | **zoom 9** 줄 값 |
| Minimum zoom | 6 | 9 |
| Maximum zoom | 8 | 12 |
| DPI | 96 | 96 |
| Background color | `#0B1220` (바다색. 비워 두면 투명 → 검정으로 변환됨) | 같게 |
| Tile format | PNG | PNG |
| Tile width / height | 256 / 256 | 256 / 256 |
| Use inverted tile Y axis (TMS) | **체크 안 함** | **체크 안 함** |
| Output directory | `D:\qgis_tiles` | `D:\qgis_tiles` (같은 폴더) |
| Output html | 비워 둠 (건너뛰기) | 비워 둠 |

범위 칸에는 `112.50000,140.62500,27.05913,45.08904 [EPSG:4326]` 처럼 dry-run 이 출력한 줄을 그대로 붙여넣으면 됩니다.
RKSI 예에서 1차는 수백 장, 2차는 약 2,000장이며 PC 에 따라 몇 분에서 수십 분 걸립니다.
끝나면 `D:\qgis_tiles\9\435\198.png` 처럼 `{z}\{x}\{y}.png` 구조가 생깁니다.
`D:\qgis_tiles` 에 있는 아무 PNG 나 열어 보고 스타일이 의도대로인지 확인합니다.

### 4.6 기기용으로 변환
```powershell
py tools\make_tiles.py RKSI --out D:\sd_tiles --src-dir D:\qgis_tiles `
    --attribution "(c) OpenStreetMap contributors, Natural Earth"
```
- `--src-dir` 폴더에서 필요한 범위의 타일만 골라 `.bin` 으로 바꿉니다 (네트워크 사용 없음). 원본에 없는 타일은 "missing" 으로 세고 건너뜁니다.
- `--attribution` 은 지도 오른쪽 아래에 항상 표시될 저작권 문구입니다. **ASCII 로만** 쓰세요 (`©` 대신 `(c)`, 기기 표기 글꼴에 `©` 가 없음).
- 원본 PNG 를 다시 만들었으면 `D:\sd_tiles` 를 지우고 다시 변환합니다 (이미 있는 `.bin` 은 건너뛰기 때문).
- 색을 조금 더 어둡게: `--brightness 0.8`, 채도 낮추기: `--saturation 0.6`, 대비: `--contrast 1.1`.

## 5. 방법 B: 오프라인 사용을 허용하는 타일 서비스

요금제가 **대량 다운로드(bulk download / offline / prefetch)를 명시적으로 허용**하는지 먼저 확인합니다. 허용하지 않는 요금제로 받으면
계정이 차단될 수 있고 약관 위반입니다.

1. 서비스에 가입해 API 키를 받고, 타일 URL 형식과 요구하는 저작권 문구를 확인합니다.
   예 (Thunderforest, 대량 다운로드 허용 요금제 기준): `https://tile.thunderforest.com/transport-dark/{z}/{x}/{y}.png?apikey={key}`,
   표기 `Maps (c) Thunderforest, Data (c) OpenStreetMap contributors`
2. 키는 명령 기록에 남지 않게 환경 변수로 줍니다:
   ```powershell
   $env:TILE_API_KEY = "발급받은 키"
   py tools\make_tiles.py RKSI --dry-run --out D:\sd_tiles        # 요청 수 확인 (요금제 한도와 비교)
   py tools\make_tiles.py RKSI --out D:\sd_tiles `
       --url "https://tile.thunderforest.com/transport-dark/{z}/{x}/{y}.png?apikey={key}" `
       --attribution "Maps (c) Thunderforest, Data (c) OpenStreetMap contributors"
   Remove-Item Env:TILE_API_KEY
   ```
- 요청 사이 0.2초씩 쉽니다 (`--delay`, 0.05 미만은 거부). 2,172장이면 약 10분입니다.
- 한 번에 5,000장을 넘으면 실행하지 않습니다 (`--max-tiles`). 약관이 허용할 때만 올리세요.
- 429(요청 과다)·5xx 는 기다렸다가 다시 시도하고, 401/403(키·요금제 문제)은 바로 멈춥니다.
- 중간에 멈춰도 다시 실행하면 이미 받은 타일은 건너뛰고 이어 받습니다.
- 512px(@2x) 타일은 256px 로 줄여 저장합니다.

## 6. SD 카드에 넣기
1. 변환 결과 폴더(`D:\sd_tiles`)를 SD 카드 루트의 **`tiles`** 폴더로 복사합니다. 결과가 다음과 같아야 합니다:
   ```
   F:\tiles\attribution.txt
   F:\tiles\6\52\23.bin
   F:\tiles\9\435\198.bin
   ...
   ```
   작은 파일이 수천 개라 탐색기보다 `robocopy` 가 빠릅니다:
   ```powershell
   robocopy D:\sd_tiles F:\tiles /E /MT:8
   ```
2. 탐색기에서 **꺼내기**(안전하게 제거) 후 카드를 뺍니다.
3. 카드를 기기에 넣고 **전원을 다시 켭니다** (카드는 부팅 때만 인식).
4. 시리얼 로그(`idf.py monitor`)에 `map tiles found, attribution "..."` 가 나오면 성공입니다.
   지도 오른쪽 아래에 저작권 문구가 보이고, 공항 주변에 지도가 그려집니다.

## 7. 다른 공항 추가하기
같은 `--out` 폴더에 다른 공항을 이어서 만들면 됩니다 (겹치는 타일은 건너뜀).
```powershell
py tools\make_tiles.py RKPC --dry-run --out D:\sd_tiles                      # 제주: 범위 확인
# 방법 A: 그 범위로 QGIS 타일 생성(4.5)을 다시 실행한 뒤
py tools\make_tiles.py RKPC --out D:\sd_tiles --src-dir D:\qgis_tiles --attribution "(c) OpenStreetMap contributors, Natural Earth"
```
`attribution.txt` 는 마지막 실행의 문구로 덮어씁니다. 여러 제공자를 섞었다면 모든 출처를 한 줄에 적으세요.

## 8. 문제 해결

| 증상 | 원인과 해결 |
|---|---|
| 상태 표시줄에 "지도 타일 없음", 로그에 `map tiles not found` | 카드 루트에 `tiles` 폴더가 없음, FAT32 가 아님, 카드를 넣은 뒤 재부팅 안 함 |
| 지도가 위아래로 뒤섞여 보임 | QGIS 에서 **TMS(Y축 반전)** 를 체크함 → 체크 해제하고 다시 생성, `D:\sd_tiles` 지우고 다시 변환 |
| 지도 일부만 보이고 나머지는 격자 | 그 줌·범위의 원본이 없음. 변환 결과의 `missing` 수 확인. QGIS 범위를 dry-run 값으로 넣었는지, 2회 실행했는지 확인 |
| 바다가 검정 | QGIS 타일 도구의 Background color 가 비었음 (투명 → 검정) |
| QGIS 지명의 한글이 □ 로 나옴 | 라벨 글꼴을 Malgun Gothic 으로 |
| 지도 오른쪽 아래 저작권 문구의 일부 글자가 안 보임 | `©` 등 ASCII 밖 글자 → `(c)` 로 다시 변환 (`attribution.txt` 만 직접 고쳐도 됨) |
| `tile ...: not an image` | 서버가 이미지 대신 오류 페이지를 줌 (키·요금제·URL 확인) |
| `HTTP 401/403: access denied` | API 키가 틀렸거나 요금제가 허용하지 않음 |
| `exceed --max-tiles` | `--zoom`·`--radius-km` 를 줄이기 |
| `Pillow is required` | 2.1 의 `py -m pip install pillow` |
| `airport XXXX not found` | 공항 표에 없는 코드 → `--lat --lon` 사용 |
| 로그에 `... bytes (expected 131072)` | 복사 중 손상된 파일. 그 파일을 지우고 다시 복사 |

## 9. 파일 형식 (참고)
- 경로: `/sdcard/tiles/{z}/{x}/{y}.bin` — XYZ(구글·OSM 방식) 번호, Web Mercator(EPSG:3857), 줌 6–12
- 내용: 256x256 픽셀 **RGB565 리틀엔디언**, 헤더 없음, 정확히 131,072 바이트 (`R5 G6 B5`, 하위 바이트 먼저)
- `/sdcard/tiles/attribution.txt`: 첫 줄이 지도 화면의 저작권 표기 (없으면 menuconfig 의 `APP_MAP_ATTRIBUTION`)
- 기기는 화면에 필요한 타일만 읽어 PSRAM 에 최대 24장 캐시합니다. 없는 타일은 격자로 그립니다.
