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
│   ├── storage/    ✅ LittleFS(/storage), NVS 설정, FR24 토큰(별도 키), 웹 PIN
│   ├── net/        ✅ Wi-Fi(자동 재연결), SNTP(KST), HTTPS GET → PSRAM 버퍼
│   ├── services/   ✅ net_worker (공항 조회·캐시, 항공기 폴링, 오류 처리, 사용량, OTA), fr24_client, fr24_parse
│   │               ⏳ 하루 크레딧 예산 적용 (6단계)
│   ├── map/        ⏳ geo(좌표 변환), tile_cache(LRU), tile_loader(SD 읽기 태스크)
│   ├── ota/        ✅ GitHub Releases OTA + 롤백
│   ├── ui/         ✅ LVGL 포팅, 상태 표시줄, 빈 레이더 화면, 설정 화면, OTA 팝업
│   │               ⏳ 지도, 항공기 레이어, 상세 패널, 공항 입력 화면
│   └── web/        ✅ 웹 설정 (http://flight-radar.local, PIN 인증, REST API)
├── assets/fonts/   # LittleFS 이미지로 굽는 한글 TTF (Noto Sans KR 서브셋)
├── tools/          # make_fonts.py  ⏳ make_tiles.py
├── test/           # 순수 로직 단위 테스트 앱 (IDF Unity) + fixtures/ (FR24 응답 예시)
└── docs/
```

## 2. 컴포넌트 의존성 (단방향)

```
main ──► ui ──► board
          │ ├─► map (geo, tile_cache, tile_loader)        ⏳
          │ └─► app_core ◄── services (fr24_client, net_worker)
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
| | `APP_EVT_AIRPORT_UPDATED` / `APP_EVT_AIRPORT_ERROR` | — / HTTP 상태(int) | ✅ |
| | `APP_EVT_AIRCRAFT_UPDATED`, `APP_EVT_API_STATUS` | — (`app_state` 에서 읽음) | ✅ |
| | `APP_EVT_TILE_READY` | z/x/y | ⏳ 3단계 |
| | `APP_EVT_OTA_AVAILABLE` / `_PROGRESS` / `_DONE` | `ota_release_t` / int / `esp_err_t` | ✅ |
| UI → 서비스 | `APP_EVT_REQ_SET_AIRPORT` | `char[5]` 공항 코드 (조회 성공 뒤 설정에 저장) | ✅ net_worker, ⏳ 화면(5단계) |
| | `APP_EVT_REQ_VIEW_CHANGED` | `geo_bounds_t` | ✅ net_worker, ⏳ 지도(3단계) |
| | `APP_EVT_REQ_TILES` | 타일 목록 | ⏳ 3단계 |
| | `APP_EVT_REQ_REFRESH`, `APP_EVT_REQ_WIFI_SCAN` | — | ✅ |
| | `APP_EVT_REQ_OTA_START` / `_CHECK` | — | ✅ |
| | `APP_EVT_SETTINGS_CHANGED` | `app_settings_src_t` (웹이면 UI 가 언어·공항 반영) | ✅ |

## 4. 태스크 / 코어

| 태스크 | 코어 | 우선순위 | 스택 | 비고 |
|---|---|---|---|---|
| Wi-Fi/lwIP (시스템) | 0 | | | |
| `net_worker` | 0 | 5 | 10KB 내부 RAM | FR24·OTA HTTPS 직렬 처리 |
| `lvgl` (esp_lvgl_port) | 1 | 4 | 12KB 내부 RAM | 렌더링 (Tiny TTF 가 flash 를 읽으므로 PSRAM 스택 불가) |
| `tile_loader` ⏳ | 1 | 2 | 4KB | SD → PSRAM 타일 |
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
| 폴링 주기 | `poll_s` | `APP_FR24_POLL_SEC` (15초, 5–120) |
| 1회 최대 항공기 수 | `limit` | `APP_FR24_LIMIT` (100) |
| 하루 크레딧 예산 | `budget` | 0 (무제한) |
| 기본 줌 | `zoom` | 9 (6–12) |
| 항적 표시 | `trails` | 켬 |
| 화면 꺼짐 예약 | `off_en` / `off_start` / `off_end` | 꺼짐 / 23:00 / 07:00 |
| FR24 API 토큰 | `fr24_token` (구조체 밖) | `APP_FR24_TOKEN` (개발용) |
| 웹 PIN | `web_pin` | 처음 부팅 시 무작위 6자리 |

FR24 토큰은 웹 `/api/settings` 응답에 넣지 않고(설정 여부만), 로그에는 앞 4자리 + `***` 만 남깁니다.
HTTP 헤더에 들어가므로 출력 가능한 ASCII(공백·제어문자 제외)만 허용합니다.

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

## FR24 조회 (`services/net_worker.c`)

`net_worker` 한 태스크가 HTTPS 요청을 순서대로 처리합니다 (TLS 세션 1개).

1. **공항**: 설정의 공항 코드가 바뀌거나 `APP_EVT_REQ_SET_AIRPORT` 를 받으면 `/api/static/airports/{code}/full`.
   요청 1회에 50 크레딧이라 결과(`airport_t`)를 NVS 키 `ap_cache` 에 저장하고, 같은 공항이면 다시 요청하지 않습니다.
   캐시가 있으면 Wi-Fi 연결 전에도 공항이 표시됩니다.
2. **항공기**: `poll_interval_s` 마다 `/api/live/flight-positions/full?bounds=N,S,W,E&limit=n`.
   영역은 지도가 보낸 `APP_EVT_REQ_VIEW_CHANGED`, 없으면 공항 중심 + 기본 줌의 화면 크기(800x432) + 10% 입니다.
   결과는 `app_state` 의 더블 버퍼(PSRAM)에 쓰고 포인터를 바꾼 뒤 `APP_EVT_AIRCRAFT_UPDATED` 를 보냅니다.
3. **사용량**: 첫 폴링 성공 뒤, 이후 1시간마다 `/api/usage?period=24h` → `api_status_t.credits_24h`.
4. **OTA 확인**: `CONFIG_APP_OTA_CHECK_INTERVAL_H` 마다.

| 응답 | 상태 (`fr24_state_t`) | 동작 |
|---|---|---|
| 토큰 없음 | `NO_TOKEN` | 요청하지 않음. 설정이 바뀌면 재개 |
| 400 | `BAD_REQUEST` | 재시도 안 함. 설정 또는 지도 영역이 바뀌면 재개 |
| 401 | `BAD_TOKEN` | 폴링 중지. 설정이 바뀌면 재개 |
| 402 | `NO_CREDITS` | 폴링 중지. 다음 날(현지 자정) 또는 설정 변경 시 재개 |
| 404 (공항) | `AIRPORT_NOT_FOUND` | `APP_EVT_AIRPORT_ERROR`. 다른 공항을 고르거나 설정이 바뀌면 재개 |
| 429 | `RATE_LIMITED` | 10초부터 두 배씩, 최대 5분 뒤 재시도 |
| 5xx / 통신 / JSON | `SERVER_ERROR` / `NET_ERROR` / `PARSE_ERROR` | 위와 같은 백오프(폴링 주기보다 짧지 않게). 마지막 데이터는 `stale` 표시와 함께 유지 |

토큰은 요청할 때마다 NVS 에서 읽어 헤더를 만들고, 요청이 끝나면 토큰·헤더 버퍼를 0 으로 지운 뒤 해제합니다.
로그에는 URL(토큰 없음), HTTP 상태, 서버 오류 메시지만 남습니다.

## 단위 테스트 (`test/`)

순수 로직(`fr24_parse.c`: ISO 8601, bounds, 공항·항공기·사용량·오류 JSON)은 ESP-IDF 에 의존하지 않습니다.
`test/` 는 이 파일만 컴파일하는 IDF Unity 테스트 앱이고, `test/fixtures/` 의 응답 예시(공식 사양 예시 + 직접 만든 예외 사례)를
펌웨어에 넣어 검증합니다.

```powershell
cd test
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor     # 부팅하면 모든 테스트를 실행하고 결과를 출력
```

