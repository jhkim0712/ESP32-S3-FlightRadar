# CLAUDE.md — ESP32-S3 Flight Radar Display

이 파일은 이 저장소에서 작업하는 Claude(및 사람 개발자)를 위한 작업 지침입니다.
**작업을 시작하기 전에 이 파일 전체를 읽고, 여기 적힌 규칙을 코드보다 우선합니다.**

---

## 1. 프로젝트 목표

Waveshare **ESP32-S3-Touch-LCD-7**(7인치 800x480 RGB LCD, GT911 터치, 8MB Octal PSRAM, 16MB Flash)에서 동작하는
**공항 주변 실시간 항공기 레이더** 펌웨어를 만든다.

1. 사용자가 공항 코드(IATA `ICN` 또는 ICAO `RKSI`)를 화면 키보드 또는 웹 설정 페이지에서 입력한다.
2. 기기에 내장한 공항 표(OurAirports)에서 공항 좌표·활주로를 찾고, 그 공항을 중심으로 **지도(래스터 타일)** 를 띄운다.
3. 지도 화면 영역 안의 항공기를 **무료 공개 ADS-B API(adsb.fi / adsb.lol)** 로 주기적으로 받아 **비행기 아이콘(헤딩 방향 회전)** 과 콜사인으로 표시한다.
4. 항공기를 탭하면 상세 정보(콜사인, 항공사, 기종, 등록번호, 고도, 속도, 상승률, 스쿽, 비상 상태)를 보여 준다.
5. 지도는 줌 인/아웃과 드래그 이동을 지원한다.

## 2. 기반 저장소와 차용 범위

이 프로젝트는 `https://github.com/jhkim0712/ESP32-S3-Touch-LCD-7` (스마트 디스플레이: 전자앨범/날씨/주가/음악/OTA)을 기반으로 한다.
**하드웨어 연결, 빌드 설정, 공통 인프라만 차용**하고 나머지 기능은 삭제한다.

### 2.1 그대로 유지 (수정은 최소한으로)

| 경로 | 내용 | 비고 |
|---|---|---|
| `components/board/` | 핀 매핑(`board_pins.h`), CH422G IO 확장기, RGB LCD(ST7262) + bounce buffer, GT911 터치 리셋 시퀀스, SD 카드(SPI2) | **핀/타이밍 값은 절대 바꾸지 않는다.** 하드웨어 의존 코드는 이 컴포넌트에만 둔다 |
| `components/net/` | `wifi_mgr.c`(자동 재연결), `time_sync.c`(SNTP), `http_util.c`(`http_get_alloc`: HTTPS → PSRAM 버퍼, crt bundle) | `http_get_alloc` 의 `extra_headers` 로 `Accept` 등 헤더를 넘긴다 |
| `components/storage/` | LittleFS(`/storage`) 마운트, NVS 설정 로드/저장, 웹 PIN | `app_settings_t` 필드는 아래 9장에 맞게 교체 |
| `components/app_core/` | 공유 상태 모델 + `APP_EVENT` 이벤트 루프 구조 | 이벤트 ID와 상태 구조체는 이 프로젝트용으로 다시 정의 |
| `components/ui/` 인프라 | `ui_core.c`(esp_lvgl_port, 이벤트 → LVGL 태스크), `ui_theme.c`, `lv_mem_psram.c`(LVGL 힙 → PSRAM), `status_bar.c`, `pages/page_settings.c`(Wi-Fi 스캔·키보드, 회전, 언어) | 페이지/뷰 구조는 3·7장에 맞게 교체 |
| `components/web/` 인프라 | `web_server.c`(esp_http_server, mDNS, PIN 인증, `/api/status`·`/api/settings`·`/api/wifi/scan`·`/api/restart`), `www/index.html`(gzip 내장) | 웹 페이지는 공항/API 키/갱신 주기 설정용으로 다시 작성 |
| `components/ota/`, `web_ota.c`, `popup_ota.c` | GitHub Releases OTA + 롤백 | 유지. `APP_OTA_GITHUB_REPO` 등은 새 저장소 이름으로 변경 |
| `sdkconfig.defaults`, `partitions*.csv`, 루트 `CMakeLists.txt` | PSRAM/XIP, RGB LCD, TLS, LVGL, 파티션 | 블루투스·사진 관련 주석/항목만 정리. 프로젝트 이름은 `flight_radar` |
| `assets/fonts/NotoSansKR-subset.ttf`, `tools/make_fonts.py` | Tiny TTF 한글 폰트 | 날씨 아이콘 폰트는 삭제 |
| `.github/workflows/release.yml` | 태그 push → 빌드 → Release | 산출물 이름만 변경 |
| `docs/Schematic Diagram/`, `docs/Datasheets/` | 회로도, 데이터시트 | 하드웨어 확인 시 참고 |

### 2.2 삭제

- `components/photo/`, `components/photo_feed/`, `components/media_ble/`
- `components/services/weather.c`, `components/services/stocks.c` (`net_worker.c` 는 구조만 참고해 새로 작성)
- `components/ui/pages/page_photo.c`, `page_music.c`, `page_weather.c`, `page_stocks.c`, `page_clock.c`
- `components/ui/widget_view.c`, `components/ui/slide_view.c` (위젯형/슬라이드형 모드 개념 자체 삭제 → `ui_mode_t`, `APP_EVT_UI_MODE_CHANGED` 제거)
- `components/web/web_photos.c`, `components/web/web_feeds.c`
- `tools/prepare_photos.py`, `assets/fonts/weather-icons.ttf`, `assets/fonts/OFL-WeatherIcons.txt`
- `main/Kconfig.projbuild` 의 Weather / Stocks / BLE / Photo / Feed 메뉴
- `sdkconfig.defaults` 의 BLE 주석 블록, `CONFIG_LV_USE_LODEPNG`(타일을 RGB565 로 미리 변환하는 경우, 6장 참고)
- `docs/01-environment.md`, `docs/02-architecture.md` 는 이 프로젝트 내용으로 다시 작성

삭제 후 `grep -rn "photo\|weather\|stock\|media_ble\|feed" components main` 결과가 비어야 한다(주석 포함).

## 3. 하드웨어 요약 (출처: `components/board/include/board_pins.h`)

| 항목 | 내용 |
|---|---|
| MCU | ESP32-S3-WROOM-1-N16R8 (16MB Flash, 8MB Octal PSRAM), 240MHz |
| LCD | ST7262, 800x480, RGB565 16비트 병렬. HSYNC=46, VSYNC=3, DE=5, PCLK=7, 데이터 16핀(`BOARD_LCD_PIN_DATA0..15`) |
| 터치 | GT911, I2C0 (SDA=8, SCL=9, 400kHz), INT=GPIO4, 주소 0x5D (리셋 중 INT=LOW), RST=CH422G EXIO1 |
| IO 확장기 | CH422G (I2C 명령 주소 0x24/0x38/0x26). EXIO1=TP_RST, EXIO2=백라이트(ON/OFF만), EXIO3=LCD_RST, EXIO4=SD_CS, EXIO5=USB_SEL, EXIO6=LCD_VDD_EN |
| SD 카드 | SPI2 (MOSI=11, SCLK=12, MISO=13), CS 는 CH422G 로 상시 LOW, `/sdcard` |
| 사용 금지 | GPIO19/20(USB/CAN), GPIO43/44(UART0 콘솔), GPIO15/16(RS485). GPIO0/45 는 LCD 데이터 겸 스트래핑 핀 |
| 여유 핀 | GPIO6 |

하드웨어 주의 사항(기존 프로젝트에서 검증된 것, 유지):
- 플래시 쓰기(NVS, LittleFS, OTA) 중 캐시가 꺼지면 RGB 화면이 흘러내린다 → `CONFIG_SPIRAM_XIP_FROM_PSRAM=y` 유지.
- 내부 SRAM 이 가장 부족한 자원이다(RGB bounce buffer 32KB, Wi-Fi, TLS). **TLS 세션은 동시에 하나만** 연다.
- 백라이트는 밝기 조절이 안 된다(ON/OFF). 첫 화면을 그린 뒤 켠다.

## 4. 데이터 소스 (무료·개방형)

Flightradar24 공식 API 는 유료 구독이 필요하고 피더용 무료 API 가 없으므로 쓰지 않는다(2026-12 결정).
**키 없이 쓸 수 있는 공개 데이터만** 사용한다. 이용 조건은 바뀔 수 있으므로 구현·릴리스 전에 각 사이트에서 다시 확인한다.

### 4.1 항공기 위치: 공개 ADS-B 집계 API

| 제공자 | 요청 | 조건 (2026-12 확인) |
|---|---|---|
| **adsb.fi open data** (기본) | `GET https://opendata.adsb.fi/api/v3/lat/{lat}/lon/{lon}/dist/{nm}` (최대 250 NM) | 키 없음, **1 req/s**, **개인·비상업 용도만**, **출처(adsb.fi)와 홈페이지 링크 표기 필수**. 400/401/403/404/429 응답이 반복되면 IP 가 일시 차단됨 (`github.com/adsbfi/opendata`) |
| adsb.lol (대체) | `GET https://api.adsb.lol/v2/point/{lat}/{lon}/{nm}` (최대 250 NM) | 현재 키 없음, 한도는 부하에 따라 동적, 앞으로 피더에게 키를 줄 예정이라고 안내. API 저장소는 2026-11 보관 처리됨 |

- 두 제공자 모두 readsb / ADSBexchange v2 형식으로 응답한다: `{"ac":[...], "msg", "now"(ms), "total", ...}`.
  항목 필드: `hex`(ICAO 주소, TIS-B 는 `~` 접두), `flight`(콜사인, 공백 채움), `r`(등록번호), `t`(ICAO 기종), `category`,
  `alt_baro`(ft 숫자 또는 `"ground"`), `alt_geom`, `gs`(kt), `track`/`true_heading`(도), `baro_rate`/`geom_rate`(ft/min),
  `squawk`, `emergency`, `lat`, `lon`, `seen_pos`(초), `type`(위치 출처: `adsb_icao`, `mlat`, `tisb_*` …).
- 선택 필드는 빠지거나 null 일 수 있다(`cJSON_GetObjectItem` 결과 NULL 체크 필수). 문자열은 고정 길이 버퍼에 잘라서 복사한다.
- **출발/도착 공항(노선)과 항공편 번호는 제공되지 않는다.** 노선 조회는 공개·무료이고 조건이 명확한 소스를 찾은 경우에만 추가한다.
- 지상 차량·장애물(`category` C*), 지상국(`t` = `TWR`/`GND`)은 표시하지 않는다.
- airplanes.live 는 2026-12 현재 API 가 유료 요금제로 바뀌어(403 + 요금제 안내) 쓰지 않는다.
- **다른 서비스의 웹사이트 내부 피드(비공개 엔드포인트) 스크래핑은 금지.** 공개 API 로 문서화된 것만 쓴다.

### 4.2 요청 방식

1. 요청 영역은 **현재 화면에 보이는 지도 영역 + 10% 여유**(`geo_bounds_t`)로 계산한다. API 는 원(중심 + 반경) 질의만 받으므로
   중심 = 영역 가운데, 반경 = 중심에서 가장 먼 모서리까지 거리(해리, 올림)로 요청하고, **영역 밖 항공기는 버린다**.
2. 반경은 `APP_MAX_RADIUS_NM`(기본 120 NM, 최대 250)으로 제한한다. 응답은 항공기 1대에 약 1KB 이므로 넓을수록 커진다.
3. 남은 항공기 중 **중심에서 가까운 순으로 `max_aircraft` 대**(기본 100, 최대 150)만 스냅샷에 넣는다.
4. 폴링 주기는 설정값(기본 10초, 범위 5–120초). adsb.fi 의 1 req/s 보다 훨씬 느리게 유지한다.
5. 다음 경우 폴링을 멈춘다: 설정 화면이 열려 있음, 백라이트 OFF(화면 꺼짐 예약 시간), Wi-Fi 끊김, 400/404.
6. 상태줄에 마지막 갱신 시각(또는 오류)을 표시하고, 지도 화면에 **항공기 데이터 출처**("Aircraft: adsb.fi (https://adsb.fi)")를 항상 표시한다.

오류 처리:

| 응답 | 동작 |
|---|---|
| 400 / 404 | 재시도 안 함. 설정 또는 지도 영역이 바뀌면 재개 (adsb.fi 는 4xx 반복 시 IP 를 차단하므로 반복 금지) |
| 401 / 403 | "접근 거부" 표시, 백오프 (제공자가 키를 요구하게 되었거나 차단) |
| 429 | 지수 백오프(10s → 20s → … 최대 5분) |
| 5xx / 통신 / JSON 오류 | 백오프(폴링 주기보다 짧지 않게) 후 재시도, 마지막 데이터는 "오래됨" 표시와 함께 유지 |

### 4.3 공항 정보: OurAirports (퍼블릭 도메인)

- `tools/make_airports.py` 가 `https://davidmegginson.github.io/ourairports-data/` 의 `airports.csv`, `runways.csv` 를 받아
  대형·중형 공항(+ 정기편과 IATA 코드가 있는 소형 공항)만 골라 `assets/airports.tsv`(탭 구분, 약 750KB)를 만든다.
  이 파일은 LittleFS 이미지(`/storage/airports.tsv`)에 들어간다. 데이터를 갱신하려면 스크립트를 다시 실행해 커밋한다.
- 형식: `ICAO \t IATA \t lat \t lon \t elevation_ft \t country \t city \t name \t runways`,
  runways = `le_ident,le_lat,le_lon,le_hdg,he_ident,he_lat,he_lon,he_hdg,length_ft` 를 `;` 로 구분 (`components/services/airport_db.h`).
- 공항 조회는 네트워크가 필요 없다(`net_worker` 에서 파일을 한 줄씩 읽음, LVGL 태스크에서 하지 않는다).

## 5. 기능 요구사항

### 5.1 화면 구성 (800x480, 회전 0° 기준)

```
┌──────────────────────────────────────────────────────────────────┐
│ status_bar: [Wi-Fi] RKSI 인천국제공항   12:34:56 KST   갱신 3s 전 [⚙] │  ← lv_layer_top (기존 status_bar 재사용)
├──────────────────────────────────────────────┬───────────────────┤
│                                              │  상세 패널         │
│          지도 (타일) + 항공기 아이콘           │  (항공기 선택 시   │
│          공항 마커 + 활주로 선                 │   오른쪽에서 슬라이드, │
│          [+] [-] [⌖공항으로]                  │   폭 260px)        │
│                     축척 막대 / ⓒ 지도 저작권  │                   │
└──────────────────────────────────────────────┴───────────────────┘
```

- **공항 입력**: 상태줄의 공항 이름을 탭하면 입력 화면(LVGL 키보드, 대문자 영문/숫자, 3–4자). 최근 공항 5개를 버튼으로 보여 준다(NVS).
  입력 → 공항 표(`airport_db`) 조회 → 성공 시 지도 중심 이동, 실패 시 오류 메시지.
- **지도**: Web Mercator 래스터 타일(256x256). 기본 줌 9(공항 주변 약 ±80km), 범위 6–12.
  핀치 줌은 GT911 멀티터치가 필요하므로 1차 구현은 [+]/[-] 버튼과 더블 탭, 드래그 이동만 지원.
- **공항 표시**: 공항 중심 마커, 활주로 양 끝 좌표(`runways[]`, `geo_runway_reciprocal` 로 짝짓기)로 활주로를 선(`lv_line`)으로 그린다.
- **항공기 아이콘**: 24x24 비행기 이미지(ARGB8888 또는 A8 + 색상)를 `track` 으로 회전(`lv_image_set_rotation`, 0.1도 단위).
  색상은 고도별(지상 회색, <10,000ft 초록, <25,000ft 노랑, 그 이상 파랑 등, `ui_theme.c` 에 상수로).
  아이콘 옆에 `callsign`(없으면 `reg`, 그것도 없으면 `hex`) 라벨. 줌 7 이하에서는 라벨 숨김.
- **움직임 보간(dead reckoning)**: 폴링 사이에도 1초마다 `gspeed`·`track` 으로 위치를 외삽해 아이콘을 이동한다.
  새 데이터가 오면 실제 위치로 보정한다. 이것이 폴링 주기를 길게 잡아 공개 API 부담을 줄이는 핵심 장치다.
- **항적(trail)**: 항공기별 최근 위치 최대 20개를 PSRAM 링 버퍼에 보관하고 옅은 선으로 표시(설정으로 끄기 가능).
- **사라짐 처리**: 응답에서 빠진 항공기는 2회 폴링 동안 반투명으로 유지 후 제거.
- **상세 패널**: 콜사인, 항공사(`operator_icao`), 기종(`type`), 등록번호(`reg`), ICAO 주소(`hex`),
  고도(ft, 그리고 m 병기, 지상이면 "지상"), 속도(kt, km/h 병기), 상승률(ft/min), 방위, 스쿽, 비상 상태(`emergency`), 위치 출처(`source`), 마지막 수신 시각.
  스쿽 7500/7600/7700 또는 `emergency` 가 none 이 아니면 빨간색 강조. 선택된 항공기는 아이콘 테두리 강조 + 지도 갱신 시에도 선택 유지(`hex` 기준).
- **목록 보기(선택)**: 오른쪽 패널을 "목록" 탭으로 전환하면 공항 거리순 항공기 목록(콜사인, 고도, 거리).
- **언어**: 기존처럼 한국어/영어 전환. 한글 폰트를 불러오지 못하면 영어로 표시.

### 5.2 웹 설정 페이지 (`http://flight-radar.local`, PIN 인증 유지)

- 공항 코드, 데이터 출처(adsb.fi / adsb.lol), 폴링 주기, 최대 표시 항공기 수, 항적 표시, 기본 줌, 화면 꺼짐 시간대
- 상태: 펌웨어 버전, Wi-Fi, 메모리, 데이터 출처 상태(마지막 응답 코드/시각, 표시 수/영역 안 수, 요청 반경)
- OTA 확인/설치 (기존 유지)
- `WEB_HOSTNAME` 을 `flight-radar` 로 바꾸고 `wifi_mgr` 의 DHCP 호스트 이름도 같게 맞춘다.

## 6. 지도 타일

### 6.1 좌표 변환 (Web Mercator, `components/map/geo.c` 에 순수 함수로 구현하고 단위 테스트 작성)

```
n      = 2^zoom
x_px   = (lon + 180) / 360 * n * 256
y_px   = (1 - ln(tan(lat_rad) + 1/cos(lat_rad)) / π) / 2 * n * 256
tile_x = floor(x_px / 256),  tile_y = floor(y_px / 256)
m/px   = 156543.03392 * cos(lat_rad) / n       // 축척 막대용
```
- 내부 계산은 `double`(ESP32-S3 FPU 는 single 만 하드웨어 지원이지만 위경도 정밀도를 위해 double 유지, 호출 빈도가 낮음).
  아이콘 1초 외삽처럼 자주 하는 계산은 화면 픽셀 좌표 기준 `float` 로 한다.
- 화면 영역 → `bounds`: 지도 뷰의 네 모서리 픽셀을 역변환해 N/S/W/E 를 구한다(역변환 함수도 같은 파일에).

### 6.2 타일 공급 방식

**기본: PC 에서 미리 만든 타일을 SD 카드에 넣는다** (네트워크·TLS·PNG 디코딩 부담 없음).

- `tools/make_tiles.py <ICAO> --zoom 6-12 --radius-km 150 --out F:\tiles`
  - 공항 좌표는 `assets/airports.tsv` 에서 찾고, `--lat --lon` 으로 직접 줄 수도 있다.
  - 타일 URL 템플릿과 API 키는 인자/환경 변수로 받는다(예: MapTiler, Stadia, Thunderforest 등 **사전 다운로드를 허용하는 제공자**).
    **OpenStreetMap 공식 타일 서버(`tile.openstreetmap.org`)는 사용 정책상 대량 사전 다운로드를 허용하지 않으므로 기본값으로 쓰지 않는다.**
    선택한 제공자의 이용 약관과 저작권 표기 문구를 README 에 적는다.
  - 다운로드한 PNG 를 **RGB565 리틀엔디언 raw** 로 변환해 `/sdcard/tiles/{z}/{x}/{y}.bin` (256x256x2 = 131,072 바이트)으로 저장.
    LVGL `lv_image_dsc_t`(`LV_COLOR_FORMAT_RGB565`) 로 바로 쓸 수 있게 헤더 없이 픽셀만 저장한다.
  - 레이더 화면에 맞는 어두운 지도 스타일을 권장한다(항공기 아이콘 대비). 원하면 스크립트에서 밝기/채도 조정 옵션 제공.
  - 진행률, 이미 있는 파일 건너뛰기, 요청 간 지연(기본 0.2초), User-Agent 지정.
- 해당 타일이 SD 에 없으면 회색 격자 + 위경도선만 그린다(크래시 금지). 상태줄에 "지도 타일 없음" 1회 표시.

**확장(Kconfig `APP_MAP_ONLINE_TILES`, 기본 꺼짐, 구현됨)**: 화면에 보이는 타일이 SD 에 없으면 net_worker 가 HTTPS 로 한 장씩 받아
SD 에 `.bin` + `.meta`(캐시 기한, ETag)로 저장한다. 기본 서버는 OSM 타일 서버이며 그 [타일 정책](https://operations.osmfoundation.org/policies/tiles/)
(보이는 타일만, 미리 받기 금지, 고유 User-Agent, 최소 7일 캐시, 표기)을 지킨다. PNG 디코딩은 LVGL lodepng 대신
`components/map/png_tile.c`(ROM tinfl 사용, LVGL 비의존, 단위 테스트 있음)가 하므로 `CONFIG_LV_USE_LODEPNG` 는 계속 끈다.
PC 에서 만든 타일(`.meta` 없음)은 다시 받지 않는다. 자세한 동작: `docs/03-map-tiles.md` 8장.

### 6.3 타일 캐시 (`components/map/tile_cache.c`)

- 화면 800x440 에 필요한 타일은 최대 5x3 = 15장(+ 이동 대비 여유) → PSRAM 에 **최대 24장 LRU 캐시**(약 3MB).
- SD 읽기는 별도 태스크(`tile_loader`, core 1, 낮은 우선순위)가 하고, 완료되면 이벤트로 UI 에 알린다. LVGL 태스크에서 파일 I/O 금지.
- 줌/이동 시 필요한 타일 목록을 계산해 요청 큐에 넣고, 이미 화면에서 벗어난 요청은 취소한다.

## 7. 아키텍처

### 7.1 컴포넌트 (의존성 단방향 유지)

```
main ──► ui ──► board
          │ ├─► map (geo, tile_cache, tile_loader)
          │ └─► app_core ◄── services (adsb_client, airport_db, net_worker) ──► map(geo)
          │                       │
          └──────────────────────►net ◄── ota
storage (settings, LittleFS) : 모두가 사용 가능
```

| 컴포넌트 | 파일 | 역할 |
|---|---|---|
| `services/` | `adsb_client.c`, `adsb_parse.c`, `airport_db.c` | 제공자별 URL 조립·요청, readsb JSON 파싱 → `aircraft_t[]`, 공항 표 조회 → `airport_t`. LVGL 을 모른다 |
| | `net_worker.c` | 단일 태스크에서 직렬 처리: 공항 조회 → 항공기 폴링 → OTA 확인. 백오프 |
| `map/` | `geo.c`, `ac_track.c`, `tile_cache.c`, `tile_loader.c` | 좌표 변환, 항공기 추적 표(외삽·항적·사라짐), 타일 LRU, SD 읽기 태스크 |
| `app_core/` | `app_state.c` | `airport_t`, 항공기 스냅샷(더블 버퍼), 지도 뷰 상태, API 상태 |
| `ui/` | `ui_core.c`, `status_bar.c`, `pages/page_radar.c`, `pages/page_airport_input.c`, `pages/page_settings.c`, `aircraft_layer.c`, `detail_panel.c` | 화면 |

### 7.2 이벤트 (`app_event_id_t` 재정의)

- 서비스 → UI: `APP_EVT_WIFI_CONNECTED`, `APP_EVT_WIFI_DISCONNECTED`, `APP_EVT_WIFI_SCAN_DONE`, `APP_EVT_TIME_SYNCED`,
  `APP_EVT_AIRPORT_UPDATED`, `APP_EVT_AIRPORT_ERROR`(data: `airport_db_result_t`), `APP_EVT_AIRCRAFT_UPDATED`, `APP_EVT_API_STATUS`(상태, HTTP 코드),
  `APP_EVT_TILE_READY`(data: z/x/y), `APP_EVT_OTA_*`(기존)
- UI → 서비스: `APP_EVT_REQ_SET_AIRPORT`(data: 코드 문자열), `APP_EVT_REQ_VIEW_CHANGED`(data: 새 bounds — net_worker 가 다음 폴링에 사용,
  이동이 끝나고 500ms 후 1회만 발행), `APP_EVT_REQ_REFRESH`, `APP_EVT_REQ_WIFI_SCAN`, `APP_EVT_REQ_TILES`(data: 필요한 타일 목록),
  `APP_EVT_REQ_OTA_START`, `APP_EVT_REQ_OTA_CHECK`, `APP_EVT_SETTINGS_CHANGED`(기존)

### 7.3 데이터 구조 (예시, 크기는 고정)

```c
#define APP_MAX_AIRCRAFT 150

typedef struct {
    char     hex[7], callsign[9], operator_icao[4], reg[12], type[5], category[3];
    char     squawk[5], emergency[10], source[14];
    double   lat, lon;
    int32_t  alt_ft;
    bool     on_ground, has_track;
    int16_t  gspeed_kt, track_deg, vspeed_fpm;
    time_t   ts_utc;               // 응답 "now" - seen_pos
} aircraft_t;

typedef struct {
    int        count;
    aircraft_t items[APP_MAX_AIRCRAFT];  // PSRAM (heap_caps_malloc MALLOC_CAP_SPIRAM)
    time_t     fetched_at;
} aircraft_snapshot_t;
```
- 스냅샷은 **더블 버퍼 + 뮤텍스**: net_worker 가 뒤 버퍼를 채우고 포인터를 교체한다. UI 는 이벤트를 받은 뒤 LVGL 태스크에서 읽는다.
- LVGL 객체는 항공기마다 새로 만들지 말고 **객체 풀**(`APP_MAX_AIRCRAFT` 개 미리 생성, 숨김/표시)로 재사용한다.

### 7.4 태스크 / 코어

| 태스크 | 코어 | 우선순위 | 스택 | 비고 |
|---|---|---|---|---|
| Wi-Fi/lwIP (시스템) | 0 | | | |
| `net_worker` | 0 | 5 | 10KB 내부 RAM (TLS) | ADS-B·OTA HTTPS 직렬 처리, 공항 표 조회 |
| `lvgl` (esp_lvgl_port) | 1 | 4 | 12KB 내부 RAM | 렌더링, 1초 외삽 타이머 |
| `tile_loader` | 1 | 2 | 4KB | SD → PSRAM 타일 |
| `httpd` | 0 | 5 | 6KB | 웹 설정 |
| `mdns` | 0 | 1 | 4KB (PSRAM) | |

### 7.5 메모리 예산 (8MB PSRAM)

| 항목 | 크기 |
|---|---|
| LCD 프레임버퍼 x2 | 1.5MB |
| 타일 캐시 24장 | 3.0MB |
| LVGL 힙·객체 (항공기 풀 포함) | ~1MB |
| 한글 TTF + 글리프 캐시 | ~1.5MB |
| HTTP 응답 버퍼 + cJSON 트리 (항공기 1대 약 1KB + 트리 3–4배. 줌 9 에서 100대면 약 0.5MB) | 0.5–1MB (폴링 중에만) |
| 항공기 스냅샷 x2 + 항적 | ~100KB |
| 여유 | 거의 없음 → 부팅·폴링 로그의 PSRAM 여유량으로 확인하고, 부족하면 타일 캐시 장수나 반경 상한을 줄인다 |

부팅 로그에 내부 RAM / PSRAM 여유량을 찍고(기존 main 과 같은 방식), 폴링 1회 후에도 다시 찍어 누수를 확인한다.

## 8. 빌드 / 실행

- ESP-IDF **v6.1 이상**, LVGL 9.x + esp_lvgl_port (기존 `idf_component.yml` 버전 유지)
- ```powershell
  . C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1
  idf.py set-target esp32s3
  idf.py menuconfig     # "Flight Radar Configuration": Wi-Fi, 기본 공항, 데이터 출처, 폴링 주기
  idf.py build
  idf.py -p COMx flash monitor
  ```
- 빌드는 반드시 **경고 0** 을 목표로 한다. 새 코드에서 경고가 나면 고친다.

## 9. 설정 항목

`app_settings_t` (NVS, Kconfig 기본값 → NVS 덮어쓰기 구조 유지). 기존 사진/주가/날씨 필드는 제거.

| 필드 | 기본값 | Kconfig |
|---|---|---|
| `wifi_ssid`, `wifi_pass` | "" | `APP_WIFI_SSID/PASSWORD` |
| `rotation`, `language` | 0°, KO | |
| `airport_code[5]` | `RKSI` | `APP_DEFAULT_AIRPORT` |
| `data_source` | adsb.fi | `APP_SOURCE_ADSB_FI` / `APP_SOURCE_ADSB_LOL` |
| `poll_interval_s` | 10 | `APP_POLL_SEC` (5–120) |
| `max_aircraft` | 100 | `APP_MAX_AIRCRAFT` (1–150, 가까운 순) |
| (요청 반경 상한) | 120 NM | `APP_MAX_RADIUS_NM` (Kconfig 만) |
| `default_zoom` | 9 | |
| `show_trails` | true | |
| `screen_off_start/end` | 비활성 | |
| 최근 공항 5개 | | (별도 NVS 키) |

## 10. 코딩 규칙 (기존 저장소 규칙 계승)

1. **Kconfig, `sdkconfig.defaults`, `partitions*.csv`, `CMakeLists.txt` 는 ASCII 만** 사용한다(한글 Windows 에서 cp949 로 읽혀 빌드 실패).
   C 소스 주석·문서는 한국어 UTF-8 사용.
2. **서비스는 UI 를 모른다.** 결과는 `app_state_set_*()` + `APP_EVENT` 로만 전달한다.
3. **LVGL 호출은 LVGL 태스크 또는 `lvgl_port_lock()` 안에서만.** 이벤트 핸들러에서는 `lv_async_call()` 로 넘긴다.
4. **하드웨어 핀은 `board_pins.h` 에만** 둔다.
5. HTTPS 는 `net_worker` 한 태스크에서만 연다(OTA 포함).
6. 큰 버퍼(> 4KB)는 `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`. TLS·NVS·플래시 쓰기를 하는 태스크 스택은 내부 RAM.
7. 모든 `esp_err_t` 반환값을 확인한다. 초기화 실패 중 기기 동작에 필수가 아닌 것(웹 서버, SD, 폰트)은 경고 후 계속 진행.
8. 문자열 복사는 `strlcpy`/`snprintf` 로 길이 제한. API 응답 필드 길이를 믿지 않는다.
9. 비밀값(Wi-Fi 비밀번호 등)을 로그·Git 에 남기지 않는다. `sdkconfig` 는 커밋하지 않는다(`.gitignore` 확인).
10. 새 파일 상단에 한 줄 역할 주석, 공개 헤더에는 스레드 안전성(어느 태스크에서 호출 가능한지)을 적는다.
11. 순수 로직(`geo.c`, ISO 8601 파서, bounds 계산, JSON 파서)은 하드웨어 없이 테스트할 수 있게 분리하고
    `test/` 에 IDF Unity 테스트(또는 host 빌드 테스트)를 둔다. ADS-B 응답 예시 JSON 과 공항 표 예시를 `test/fixtures/` 에 저장해 파서를 검증한다.

## 11. 작업 순서와 완료 기준

각 단계가 끝날 때마다 빌드가 통과해야 하며, 단계별로 커밋한다. 다음 단계로 넘어가기 전에 완료 기준을 확인한다.

1. **정리**: 2.2 의 파일 삭제, 이벤트/설정/Kconfig 정리, 빈 레이더 페이지 + 상태줄 + 설정 페이지만 남긴다.
   → 완료: 부팅, Wi-Fi 연결, 시각 표시, 설정 페이지 동작, 웹 설정 접속, 삭제 대상 grep 결과 없음.
2. **데이터 클라이언트**: `adsb_client.c`·`adsb_parse.c`·`airport_db.c` + `tools/make_airports.py` + `test/fixtures` 기반 파서 테스트.
   공항 조회와 영역 폴링을 시리얼 로그로 확인.
   → 완료: 오류 코드별(400/403/429/5xx) 동작이 4.2 표에 맞음, 공항 표에서 ICAO·IATA 모두 찾음.
3. **지도**: `geo.c` + 테스트, `tools/make_tiles.py`, `tile_cache`/`tile_loader`, 지도 표시·드래그·줌.
   → 완료: 공항 중심으로 타일이 이음새 없이 표시, 타일 없을 때 격자 표시, 드래그 중 30fps 이상(`CONFIG_LV_USE_SYSMON` 으로 일시 확인).
4. **항공기 레이어**: 객체 풀, 아이콘 회전·색상·라벨, 1초 외삽, 사라짐 처리, 항적.
   → 완료: 100대 표시 시 UI 끊김 없음, 폴링 사이 아이콘이 자연스럽게 이동.
5. **상호작용**: 공항 입력 화면, 최근 공항, 상세 패널, (선택) 목록 탭.
6. **폴링 제어 + 웹 설정**: 4.2 의 폴링 중지 조건(설정 화면, 화면 꺼짐), 웹 페이지 항목, 상태 표시.
7. **마무리**: OTA 저장소 이름 변경, README·docs 재작성(하드웨어, 빌드, 타일·공항 표 만들기, 데이터 출처와 이용 조건, 지도 저작권 표기), 릴리스 워크플로 확인.

## 12. 하지 말 것

- `board_pins.h` 의 핀·타이밍 값, `board_lcd.c` 의 bounce buffer 설정, `sdkconfig.defaults` 의 PSRAM/XIP/RGB 항목을 이유 없이 바꾸지 않는다.
- 웹사이트 내부의 비공개 피드(Flightradar24 `data-cloud` 등)를 스크래핑하지 않는다. 문서화된 공개 API 만, 그 이용 조건(요청 한도, 비상업, 출처 표기) 안에서 쓴다.
- 항공기 데이터 출처 표기와 지도 저작권 표기를 지도 화면에서 숨기지 않는다.
- 폴링 주기를 5초 미만으로 허용하지 않는다. 화면이 꺼져 있거나 설정 화면에 있을 때 폴링하지 않는다.
- 지도 타일 제공자의 약관을 어기는 대량 다운로드를 하지 않는다. 지도 화면에 저작권 표기를 항상 표시한다.
- LVGL 태스크에서 HTTP·SD 파일 I/O 를 하지 않는다.
- 사용자에게 묻지 않고 새 외부 라이브러리(컴포넌트 매니저 의존성)를 추가하지 않는다. 필요하면 이유와 메모리 영향을 먼저 설명한다.
