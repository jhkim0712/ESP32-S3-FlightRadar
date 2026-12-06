# 아키텍처

이 문서는 펌웨어의 폴더 구조, 컴포넌트 의존성, 이벤트 흐름, 태스크 배치를 설명합니다.
전체 요구사항과 작업 규칙은 저장소 루트의 `CLAUDE.md` 가 기준입니다.
표시: ✅ 구현됨 · ⏳ 이후 단계

## 1. 디렉터리 구조

```
ESP32-S3-FlightRadar/
├── CMakeLists.txt              # IDF 프로젝트 루트 (project: flight_radar)
├── version.txt                 # 펌웨어 버전 → esp_app_desc.version (OTA 비교 기준)
├── sdkconfig.defaults          # PSRAM/XIP, RGB LCD, TLS, LVGL 기본 설정
├── partitions.csv              # 16MB: nvs | otadata | ota_0 6MB | ota_1 6MB | littlefs 3.9MB
├── partitions_8MB.csv          # 8MB 모듈용
├── dependencies.lock           # 컴포넌트 매니저 버전 고정 (커밋)
├── main/
│   ├── main.cpp                # 초기화 순서만 담당
│   └── Kconfig.projbuild       # menuconfig "Flight Radar Configuration"
├── components/
│   ├── board/      ✅ 핀 매핑, CH422G, RGB LCD + bounce buffer, GT911, SD 카드 (하드웨어 의존 코드는 여기에만)
│   ├── app_core/   ✅ 공유 상태 + APP_EVENT 이벤트 정의
│   ├── storage/    ✅ LittleFS(/storage: 폰트, 공항 표), NVS 설정, 웹 PIN
│   ├── net/        ✅ Wi-Fi(자동 재연결), SNTP(KST), HTTPS GET → PSRAM 버퍼
│   ├── services/   ✅ net_worker (공항 조회, 항공기 폴링, 오류 처리, OTA, 온라인 타일 받기), adsb_client, adsb_parse, airport_db, tile_fetch
│   ├── map/        ✅ geo(좌표 변환), ac_track(항공기 추적 표: 외삽·항적·사라짐), tile_cache(LRU), tile_loader(SD 읽기·온라인 타일 저장 태스크),
│   │                  png_tile(PNG → RGB565, ROM tinfl)
│   ├── ota/        ✅ GitHub Releases OTA + 롤백
│   ├── ui/         ✅ LVGL 포팅, 상태 표시줄, 레이더 화면 + 지도(map_view: 타일·격자·공항·활주로·축척·드래그·줌), 설정 화면, OTA 팝업
│   │               ✅ 항공기 레이어(aircraft_layer: 객체 풀, 아이콘 회전·색, 라벨, 1초 외삽, 항적)
│   │               ✅ 상세 패널(detail_panel), 공항 입력 화면(page_airport_input, 최근 공항 5개)
│   │               ⏳ 항공기 목록 탭(선택)
│   └── web/        ✅ 웹 설정 (http://flight-radar.local, PIN 인증, REST API)
├── assets/fonts/   # LittleFS 이미지로 굽는 한글 TTF (Noto Sans KR 서브셋)
├── tools/          # make_fonts.py, make_airports.py, make_tiles.py
├── test/           # 순수 로직 단위 테스트 앱 (IDF Unity) + fixtures/ (ADS-B 응답, 공항 표, PNG 타일 예시)
└── docs/
```

## 2. 컴포넌트 의존성 (단방향)

```
main ──► ui ──► board
          │ ├─► map (geo, ac_track, tile_cache, tile_loader)
          │ └─► app_core ◄── services (adsb_client, airport_db, net_worker) ──► map(geo)
          │                       │
          └──────────────────────►net ◄── ota
storage (settings, LittleFS) : 모두가 사용 가능
web ──► app_core, storage, net, ota, board
```

- **서비스는 UI 를 모릅니다.** 결과는 `app_state_set_*()` + `APP_EVENT` 로만 전달합니다.
- **LVGL 호출은 LVGL 태스크 또는 `lvgl_port_lock()` 안에서만** 합니다. `ui_core.c` 의 이벤트 핸들러는
  이벤트 데이터를 복사해 `lv_async_call()` 로 LVGL 태스크에 넘기고, 거기서 `lv_subject` 를 갱신합니다.
- **HTTPS 는 `net_worker` 한 태스크에서만** 엽니다 (OTA 포함). TLS 세션 하나가 내부 RAM 을 수십 KB 쓰기 때문입니다.

## 3. 이벤트 (`app_core/include/app_state.h`)

| 방향 | 이벤트 | 데이터 | 상태 |
|---|---|---|---|
| 서비스 → UI | `APP_EVT_WIFI_CONNECTED` / `_DISCONNECTED` / `_SCAN_DONE` | — | ✅ |
| | `APP_EVT_TIME_SYNCED` | — | ✅ |
| | `APP_EVT_AIRPORT_UPDATED` / `APP_EVT_AIRPORT_ERROR` | — / int `airport_db_result_t` | ✅ |
| | `APP_EVT_AIRCRAFT_UPDATED`, `APP_EVT_API_STATUS` | — (`app_state` 에서 읽음) | ✅ |
| | `APP_EVT_TILE_READY` | `tile_ready_t` (z/x/y, 찾았는지) | ✅ |
| map → 서비스 | `APP_EVT_TILE_FETCH_PENDING` | — (온라인 타일: 받을 목록이 생김 → net_worker 가 `tile_loader_next_fetch` 로 꺼내고 `tile_loader_fetch_done` 으로 돌려줌) | ✅ (Kconfig `APP_MAP_ONLINE_TILES`) |
| | `APP_EVT_OTA_AVAILABLE` / `_PROGRESS` / `_DONE` | `ota_release_t` / int / `esp_err_t` | ✅ |
| UI → 서비스 | `APP_EVT_REQ_SET_AIRPORT` | `char[5]` 공항 코드 (조회 성공 뒤 설정에 저장) | ✅ 공항 입력 화면 → net_worker |
| | `APP_EVT_REQ_VIEW_CHANGED` | `geo_bounds_t` (화면 +10%, 이동이 멈추고 500ms 뒤 1회) | ✅ |
| | `APP_EVT_REQ_TILES` | `tile_request_t` (가운데부터, 최신 요청이 이전 요청을 대체) | ✅ |
| | `APP_EVT_REQ_REFRESH`, `APP_EVT_REQ_WIFI_SCAN` | — | ✅ |
| | `APP_EVT_REQ_PAUSE` | `uint32_t` `app_pause_t` 비트 (설정 화면 / 화면 꺼짐, 0 = 재개) | ✅ |
| | `APP_EVT_REQ_OTA_START` / `_CHECK` | — | ✅ |
| | `APP_EVT_SETTINGS_CHANGED` | `app_settings_src_t` (웹이면 UI 가 언어·공항 반영) | ✅ |

## 4. 태스크 / 코어

| 태스크 | 코어 | 우선순위 | 스택 | 비고 |
|---|---|---|---|---|
| Wi-Fi/lwIP (시스템) | 0 | | | |
| `net_worker` | 0 | 5 | 10KB 내부 RAM | ADS-B·OTA·온라인 타일 HTTPS 직렬 처리 (TLS 세션 1개), 공항 표 조회 |
| `lvgl` (esp_lvgl_port) | 1 | 4 | 12KB 내부 RAM | 렌더링 (Tiny TTF 가 flash 를 읽으므로 PSRAM 스택 불가) |
| `tile_loader` | 1 | 2 | 4KB (온라인 타일 켜면 6KB) | SD → PSRAM 타일, 온라인 타일 PNG 디코딩·SD 저장 |
| `httpd` | 0 | 5 | 6KB | 웹 설정 (NVS 쓰기) |
| `mdns` | 0 | 1 | PSRAM | |

## 5. 설정 저장 (NVS namespace `settings`)

`app_settings_t` 는 Kconfig 기본값을 먼저 채운 뒤 NVS 에 저장된 항목만 덮어씁니다. 항목을 추가해도
이전에 저장한 값과 호환됩니다. 범위를 벗어난 값은 무시하고 기본값을 씁니다.

| 항목 | NVS 키 | 기본값 |
|---|---|---|
| Wi-Fi SSID / 비밀번호 | `ssid` / `pass` | Kconfig |
| 화면 회전 / 언어 | `rotation` / `lang` | 0° / 한국어 |
| 공항 코드 | `airport` | `APP_DEFAULT_AIRPORT` (RKSI) |
| 데이터 출처 | `source` | `APP_SOURCE_*` (adsb.fi) |
| 폴링 주기 | `poll_s` | `APP_POLL_SEC` (10초, 5–120) |
| 최대 표시 항공기 수 | `limit` | `APP_MAX_AIRCRAFT` (100, 가까운 순) |
| 기본 줌 | `zoom` | 9 (6–12) |
| 항적 표시 | `trails` | 켬 |
| 화면 꺼짐 예약 | `off_en` / `off_start` / `off_end` | 꺼짐 / 23:00 / 07:00 |
| 웹 PIN | `web_pin` | 처음 부팅 시 무작위 6자리 |

이전 펌웨어(FR24 API)가 저장한 `fr24_token`, `budget`, `ap_cache` 키는 설정을 저장할 때 지웁니다.

## 6. 메모리 예산 (8MB PSRAM, 목표)

| 항목 | 크기 |
|---|---|
| LCD 프레임버퍼 x2 | 1.5MB |
| 타일 캐시 24장 (256x256 RGB565) | 3.0MB |
| LVGL 힙·객체 (항공기 풀 포함) | ~1MB |
| 한글 TTF + 글리프 캐시 | ~1.5MB |
| HTTP 응답 버퍼 + cJSON 트리 | ~300KB |
| 항공기 스냅샷 x2 + 항적 | ~100KB |
| 여유 | ~0.5MB |

부팅 로그(`main: free heap (boot)`)에 내부 RAM / PSRAM 여유량을 찍습니다.

## 공항·항공기 조회 (`services/net_worker.c`)

`net_worker` 한 태스크가 순서대로 처리합니다 (HTTPS 는 이 태스크에서만 → TLS 세션 1개).

1. **공항**: 설정의 공항 코드가 바뀌거나 `APP_EVT_REQ_SET_AIRPORT` 를 받으면 `/storage/airports.tsv`(OurAirports 로 만든 표)에서
   ICAO 또는 IATA 코드를 찾습니다. 네트워크가 필요 없어 Wi-Fi 연결 전에도 공항이 표시됩니다.
2. **항공기**: `poll_interval_s` 마다 공개 ADS-B API(adsb.fi 기본, adsb.lol 대체)에 원(중심 + 반경)으로 요청합니다.
   영역은 지도가 보낸 `APP_EVT_REQ_VIEW_CHANGED`(화면 + 10%), 없으면 공항 중심 + 기본 줌의 화면 크기(800x432) + 10% 입니다.
   반경은 중심에서 영역의 가장 먼 모서리까지(해리, 올림, `APP_MAX_RADIUS_NM` 이하). 영역 밖과 지상 차량·지상국은 버리고,
   가까운 순으로 `max_aircraft` 대를 `app_state` 더블 버퍼(PSRAM)에 쓴 뒤 `APP_EVT_AIRCRAFT_UPDATED` 를 보냅니다.
3. **OTA 확인**: `CONFIG_APP_OTA_CHECK_INTERVAL_H` 마다.

폴링 중지: Wi-Fi 끊김, 400/404, 그리고 UI 가 `APP_EVT_REQ_PAUSE` 로 알린 이유 — 기기 설정 화면이 열림(`page_settings` 생성/삭제 시
`ui_pause_update()`), 화면 꺼짐 예약(`ui/screen_power.c`: 2초마다 현지 시각을 `settings_screen_off_at()` 으로 판정하고, 예약 시간 안이며
마지막 터치 후 2분이 지났으면 백라이트 OFF, `lv_layer_sys` 의 투명 막이 깨우는 첫 터치를 받음). 멈춘 이유는 `api_status_t.paused` 로
상태 표시줄·웹에 보이고, 풀리면 마지막 요청에서 5초가 지난 시점에 바로 다시 요청합니다. OTA 확인은 멈추지 않습니다.

| 응답 | 상태 (`api_state_t`) | 동작 |
|---|---|---|
| 400 / 404 | `BAD_REQUEST` | 재시도 안 함. 설정 또는 지도 영역이 바뀌면 재개 (adsb.fi 는 4xx 반복 시 IP 차단) |
| 401 / 403 | `DENIED` | 10초부터 두 배씩, 최대 5분 뒤 재시도 |
| 429 | `RATE_LIMITED` | 위와 같은 백오프 |
| 5xx / 통신 / JSON | `SERVER_ERROR` / `NET_ERROR` / `PARSE_ERROR` | 백오프(폴링 주기보다 짧지 않게). 마지막 데이터는 `stale` 표시와 함께 유지 |
| 공항 표에 없음 / 표 파일 없음 | `AIRPORT_NOT_FOUND` / `NO_AIRPORT_DB` | `APP_EVT_AIRPORT_ERROR`. 화면에서 고른 공항이면 이전 공항 유지 |

## 항공기 레이어 (`ui/aircraft_layer.c` + `map/ac_track.c`)

- **추적 표** (`ac_track`, 순수 C, LVGL 힙 = PSRAM 약 45KB): `APP_EVT_AIRCRAFT_UPDATED` 마다 스냅샷을 hex 기준으로 합칩니다.
  같은 항공기는 같은 칸을 유지하고, 칸 i 는 LVGL 객체 풀의 칸 i(아이콘 + 라벨, `APP_MAX_AIRCRAFT` 개를 미리 생성)와 짝입니다.
  응답에서 빠지면 `missed` 를 올려 2회 폴링 동안 반투명, 그 뒤 칸을 비웁니다. 표가 차면 사라지는 중인 칸을 새 항공기에 줍니다.
- **외삽**: 위치의 나이(응답 시각 - `ts_utc`)만큼 앞선 시각을 기준으로 잡고, 1초 타이머마다 `track`·`gspeed` 로 직진 위치를 구합니다
  (지상·방위 없음·속도 0 이면 그대로, 최대 60초). 위치는 줌 0 월드 픽셀로 보관해 화면 좌표 변환은 곱셈·뺄셈만 합니다
  (`ui_map_projection` / `ui_map_project`).
- **아이콘**: 24x24 A8 비행기 모양을 부팅 때 다각형에서 그리고(4x4 슈퍼샘플링), `image_recolor` 로 고도별 색, `lv_image_set_rotation` 으로 회전.
  색·회전·투명도·라벨 글자는 바뀐 경우에만 LVGL 을 부릅니다.
- **항적**: 칸마다 받은 실제 위치 20점 링 버퍼 + 마지막 선분은 지금(외삽) 위치까지. 지도 전체를 덮는 투명 객체의 `DRAW_MAIN` 에서
  `lv_draw_line` 으로 그립니다. 3px 미만 선분은 합치고 화면 밖 선분은 건너뛰며, 드래그 중에는 그리지 않습니다.

### 선택과 상세 패널

- 지도 탭(`map_view` 의 SHORT_CLICKED, 더블 탭 아님) → `ui_aircraft_tap()` 이 28px 안의 가장 가까운 아이콘을 찾아 hex 로 선택합니다.
  빈 곳을 탭하면 선택을 풉니다. 선택은 hex 로 기억하므로 새 스냅샷에서 칸이 바뀌어도 유지되고, 선택 링이 아이콘을 따라갑니다.
- 스냅샷을 합칠 때마다 선택한 항공기의 데이터를 `detail_panel` 에 보냅니다. 표에서 지워지면 패널은 마지막 데이터 + "수신 끊김".
- 패널(폭 260px)은 지도 뷰의 자식으로 오른쪽에서 밀려 나오고, `ui_map_set_right_inset()` 으로 지도 버튼과 출처 표기를 패널 왼쪽으로 옮겨
  출처 표기가 가려지지 않게 합니다.

### 공항 입력

- 상태 표시줄의 공항 이름 탭 → 레이더 화면 위에 입력 화면(대문자·숫자 키보드, 3–4자). `APP_EVT_REQ_SET_AIRPORT` 를 보내고
  `APP_EVT_AIRPORT_UPDATED`(닫힘) 또는 `APP_EVT_AIRPORT_ERROR`(data: `airport_db_result_t`, 오류 문구)를 기다립니다.
- 최근 공항 5개: `net_worker` 가 공항 조회에 성공할 때마다 ICAO(없으면 IATA) 코드를 NVS `recent_ap` 에 맨 앞으로 넣습니다
  (`recent_airports_push`, 바뀐 경우에만 쓰기).

## 단위 테스트 (`test/`)

순수 로직(`storage/settings_logic.c`: 최근 공항 목록·화면 꺼짐 시간 판정, `adsb_parse.c`: readsb JSON·거리순 선택·영역 필터, `airport_db.c`: 공항 표 한 줄 해석, `map/geo.c`: Web Mercator,
`map/ac_track.c`: 스냅샷 합치기·외삽·항적)은 ESP-IDF 에 의존하지 않습니다.
`test/` 는 이 파일만 컴파일하는 IDF Unity 테스트 앱이고, `test/fixtures/` 의 응답 예시(공식 사양 예시 + 직접 만든 예외 사례)를
펌웨어에 넣어 검증합니다.

```powershell
cd test
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor     # 부팅하면 모든 테스트를 실행하고 결과를 출력
```

