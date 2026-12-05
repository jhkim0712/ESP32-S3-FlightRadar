# 개발 환경, 하드웨어, 라이브러리

## 1.1 프레임워크: **ESP-IDF v6.1 이상**

| 판단 기준 | ESP-IDF | Arduino-ESP32 v3.x |
|---|---|---|
| RGB LCD 안정성 설정 (`SPIRAM_XIP_FROM_PSRAM`, `LCD_RGB_ISR_IRAM_SAFE`, bounce buffer) | sdkconfig 로 직접 제어 | 미리 빌드된 라이브러리라 sdkconfig 변경 불가 |
| OTA·설정 저장 중 화면 | Flash 쓰기 중에도 PSRAM XIP 로 화면 유지 | Flash 쓰기 때마다 화면이 흔들리거나 밀림(drift) |
| TLS 메모리 | mbedTLS 를 PSRAM 에 할당, 동적 버퍼 | 기본값 고정 |
| 파티션·롤백 | 커스텀 파티션, `APP_ROLLBACK` | 가능하지만 번거로움 |

800x480 RGB 패널은 CPU 개입 없이 PSRAM 프레임버퍼를 계속 스캔아웃합니다. Wi-Fi·TLS·SD·OTA(Flash 쓰기)가 동시에 돌 때
PSRAM 대역폭과 캐시 비활성화가 화면 흔들림의 주원인이며, 이를 막는 설정은 Arduino 코어에서 바꿀 수 없어 ESP-IDF 를 씁니다.

### 설치 (Windows)
1. **ESP-IDF Installation Manager(EIM)** 로 **v6.1 이상** 설치 (예: `C:\esp\v6.1.1\esp-idf`, 도구: `C:\Espressif\tools`)
2. VS Code 사용 시 확장 **"ESP-IDF" (Espressif)** 설치 후 IDF 경로 지정
3. PowerShell 에서 (EIM 설치는 `export.ps1` 이 도구를 찾지 못하므로 EIM 이 만든 프로필 스크립트를 사용, 버전은 설치한 것에 맞게):
   ```powershell
   . C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1
   cd D:\Projects\ESP32-S3-FlightRadar
   idf.py set-target esp32s3      # sdkconfig.defaults 적용
   idf.py menuconfig              # "Flight Radar Configuration": Wi-Fi, 기본 공항, FR24 토큰(개발용), sandbox
   idf.py build
   idf.py -p COMx flash monitor   # 보드의 USB(UART) 포트
   ```
4. **Flash 용량 확인**: `python -m esptool -p COMx flash-id`
   - `16MB` → 기본 `partitions.csv` (N16R8, 이 보드에서 확인됨)
   - `8MB` → `sdkconfig.defaults` 에서 `FLASHSIZE_8MB`, `partitions_8MB.csv` 로 변경

> `sdkconfig.defaults`, `Kconfig*`, `partitions*.csv`, `CMakeLists.txt` 에는 **한글을 쓰면 안 됩니다.**
> 한글 Windows 에서 IDF 설정 도구가 이 파일들을 cp949 로 읽어 빌드 설정 단계에서 실패합니다.

---

## 1.2 하드웨어 매핑 (`components/board/include/board_pins.h`)

### RGB LCD (ST7262, RGB565 16-bit)
| 신호 | GPIO | | 신호 | GPIO |
|---|---|---|---|---|
| HSYNC | 46 | | PCLK | 7 |
| VSYNC | 3 | | DE | 5 |
| B3 B4 B5 B6 B7 | 14 38 18 17 10 | | DISP_EN | 없음 |
| G2 G3 G4 G5 G6 G7 | 39 0 45 48 47 21 | | | |
| R3 R4 R5 R6 R7 | 1 2 42 41 40 | | | |

타이밍: PCLK 16 MHz, HSYNC pulse/back/front = 4/8/8, VSYNC = 4/8/8, `pclk_active_neg = 1`

### I2C 버스 (공유) — SDA 8, SCL 9, 400 kHz
| 장치 | 주소 | 비고 |
|---|---|---|
| GT911 터치 | 0x5D | INT = GPIO4, RST = CH422G EXIO1 |
| CH422G IO 확장기 | 0x24 (설정), 0x38 (출력), 0x26 (입력) | 레지스터 방식이 아니라 **주소 자체가 명령** |

### CH422G 출력 비트
| EXIO | 기능 | 부팅 값 |
|---|---|---|
| 1 | CTP_RST (GT911 리셋) | LOW → HIGH |
| 2 | DISP (백라이트 부스트 EN) | LOW → 첫 화면을 그린 뒤 HIGH (ON/OFF만 가능, 밝기 조절 불가) |
| 3 | LCD_RST | HIGH |
| 4 | SDCS | LOW (상시 선택) |
| 5 | USB_SEL (GPIO19/20을 USB 또는 CAN으로 전환) | HIGH (Waveshare 기본값) |
| 6 | LCD_VDD_EN (패널 전원 승압 EN) | HIGH (회로도 V1.2에서 확인) |

### 초기화 순서 (`components/board/board.c`)
```
CH422G[0x24] ← 0x01          // IO0~7 출력 모드
CH422G[0x38] ← 0x68          // LCD_VDD_EN, USB_SEL, LCD_RST high / TP_RST low / 백라이트 OFF
TP_RST low, GPIO4 ← LOW      // INT low 상태에서 리셋 해제 → GT911 주소 0x5D
TP_RST high, 60ms 대기
GPIO4 → input, 50ms 대기
RGB 패널 생성 → GT911 드라이버 → LVGL → 첫 화면 → 백라이트 ON
```

### microSD (SPI2)
MOSI 11, SCLK 12, MISO 13, CS = CH422G EXIO4 (상시 LOW) → `sdspi` 설정에서 `gpio_cs = GPIO_NUM_NC`

### 사용하면 안 되는 핀
GPIO19/20 (USB 또는 CAN), GPIO43/44 (UART0 콘솔), GPIO15/16 (RS485). GPIO0/45/46 은 LCD 데이터로 쓰이는 스트래핑 핀입니다. 남는 핀은 Sensor AD 헤더의 GPIO6 정도입니다.

---


## 1.3 라이브러리 구성

| 용도 | 채택 | 출처 |
|---|---|---|
| GUI | **lvgl/lvgl ^9.3** (현재 9.5) | Component Registry |
| LVGL 포팅 | **espressif/esp_lvgl_port ^2.4** (태스크, lock, RGB bounce buffer, tearing 방지) | Registry |
| 터치 | **espressif/esp_lcd_touch_gt911** | Registry |
| RGB LCD | `esp_lcd` (`esp_lcd_new_rgb_panel`) | IDF 내장 |
| IO 확장기 | 자체 CH422G 드라이버 (`i2c_master`) | 직접 작성 |
| JSON | **espressif/cjson** (노드는 PSRAM 에 할당) | Registry |
| Wi-Fi 설정 | `esp_wifi` + 화면 키보드 설정 페이지 + 웹 설정 + NVS | IDF 내장 |
| HTTPS | `esp_http_client` + `esp_crt_bundle` | IDF 내장 |
| NTP | `esp_netif_sntp` + `TZ=KST-9` | IDF 내장 |
| OTA | `esp_https_ota` + `app_update` (rollback) | IDF 내장 |
| 웹 설정 | `esp_http_server` + **espressif/mdns** | IDF / Registry |
| 내부 파일시스템 | **joltwallet/littlefs** | Registry |
| SD 카드 | `sdspi` + FATFS | IDF 내장 |
| 한글 폰트 | LVGL **Tiny TTF** + Noto Sans KR 서브셋 (LittleFS) | LVGL |
| 지도 타일 | PC 에서 RGB565 raw 로 변환해 SD 카드에 저장 (기기에서 PNG 디코딩 안 함) | 3단계 `tools/make_tiles.py` |

## 1.4 요구사항 검토 결과

1. **Flightradar24 API.** 공식 API(`fr24api.flightradar24.com`)와 토큰만 사용합니다. 웹사이트의 비공식 피드는 쓰지 않습니다.
   API 키를 만들려면 활성 구독이 필요하고, 요청은 크레딧으로 과금됩니다 (2026-12 사양 기준: 항공기 위치 full 은
   반환된 항공기 1대당 8 크레딧, 빈 응답 1, 공항 full 1회 50. 요금제별 월 크레딧·분당 요청 수 한도가 있습니다).
   그래서 화면에 보이는 영역만 요청하고(bounds), 폴링 사이에는 위치를 외삽해 요청 수를 줄이며, 공항 정보는 NVS 에 캐시합니다.
   요금과 한도는 바뀔 수 있으므로 API 포털에서 확인합니다.
2. **지도 타일.** OpenStreetMap 공식 타일 서버는 대량 사전 다운로드를 허용하지 않으므로, 사전 다운로드를 허용하는
   제공자의 타일을 PC 에서 받아 SD 카드에 넣습니다. 지도 화면에는 저작권 표기를 항상 표시합니다.
3. **핀치 줌.** GT911 멀티터치가 필요해 1차 구현은 [+]/[-] 버튼, 더블 탭, 드래그만 지원합니다.
4. **한글 표시.** Montserrat 에는 한글이 없어 Tiny TTF + Noto Sans KR 서브셋을 씁니다. 폰트를 못 읽으면 영어로 표시합니다.
5. **백라이트 밝기 조절 불가.** CH422G 로 ON/OFF 만 할 수 있습니다 (화면 꺼짐 예약만 가능).
6. **GitHub API 제한.** 비인증 요청은 IP 당 시간당 60회입니다. 6시간 주기 확인이면 충분하며 public 저장소 Release 를 전제로 합니다.

## 1.5 핵심 sdkconfig (`sdkconfig.defaults`)
| 설정 | 이유 |
|---|---|
| `SPIRAM_MODE_OCT`, `SPEED_80M` | 8MB Octal PSRAM |
| `SPIRAM_XIP_FROM_PSRAM` | Flash 쓰기 중에도 화면 유지 (OTA/NVS/LittleFS) |
| `LCD_RGB_ISR_IRAM_SAFE`, `LCD_RGB_RESTART_IN_VSYNC` | 캐시 비활성 시 ISR 동작 보장, 화면 밀림 자동 복구 |
| `DATA_CACHE_64KB`, `LINE_64B` | PSRAM 프레임버퍼 대역폭 |
| `MBEDTLS_EXTERNAL_MEM_ALLOC`, `DYNAMIC_BUFFER` | TLS 세션당 내부 RAM 절약 |
| `SPIRAM_MALLOC_RESERVE_INTERNAL=48KB` | DMA·bounce buffer·Wi-Fi 용 내부 RAM 확보 |
| `BT_ENABLED=n` | 블루투스 미사용, 내부 RAM 절약 |
| `BOOTLOADER_APP_ROLLBACK_ENABLE` | OTA 실패 시 자동 복구 |
| `LV_USE_CUSTOM_MALLOC` | LVGL 힙을 PSRAM 으로 (`components/ui/lv_mem_psram.c`) |
