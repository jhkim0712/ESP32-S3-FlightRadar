# ESP32-S3 Flight Radar

[Waveshare ESP32-S3-Touch-LCD-7](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-7)(7인치 800x480 RGB LCD, GT911 터치,
8MB Octal PSRAM, 16MB Flash)에서 동작하는 **공항 주변 실시간 항공기 레이더** 펌웨어입니다.
공항 코드(IATA `ICN` / ICAO `RKSI`)를 입력하면 그 공항을 중심으로 지도를 띄우고, 키 없이 쓰는 공개 ADS-B 네트워크
([adsb.fi open data](https://github.com/adsbfi/opendata), 대체: [adsb.lol](https://adsb.lol))에서 화면 영역 안의 항공기를 받아
아이콘과 콜사인으로 표시합니다. 공항 정보는 [OurAirports](https://ourairports.com/data/)(퍼블릭 도메인) 데이터로 만든 표를 기기에 내장합니다.

## 주요 기능
- SD 카드에 미리 넣은 지도 타일(Web Mercator, 줌 6–12) 위에 공항 마커와 활주로, 축척 막대 표시. 드래그 이동, 두 번 탭·[+]/[-] 줌
- 화면 영역(+10%) 안의 항공기를 5–120초(기본 10초)마다 받아 표시. 진행 방향으로 회전하는 아이콘, 고도별 색, 콜사인 라벨, 항적
- 폴링 사이에도 1초마다 속도·방향으로 위치를 외삽해 아이콘이 계속 움직임 (공개 API 부담을 줄이면서 부드럽게 표시)
- 항공기를 탭하면 상세 정보 패널 (항공사, 기종, 등록번호, 고도, 속도, 상승률, 스쿽, 비상 상태 등). 비상이면 빨간색 강조
- 화면 키보드로 공항 변경, 최근 공항 5개
- 웹 설정 페이지(`http://flight-radar.local`, PIN), 화면 꺼짐 예약, 한국어/영어, 화면 회전
- GitHub Release 로 무선 펌웨어 업데이트(OTA)와 자동 롤백

## 데이터 출처와 이용 조건
| 데이터 | 출처 | 조건 |
|---|---|---|
| 항공기 위치 (기본) | [adsb.fi open data](https://github.com/adsbfi/opendata) | **개인·비상업 용도만**, 1초에 1회 이하, 출처(adsb.fi)와 홈페이지 링크 표기 필수. 지도 화면에 항상 표시합니다 |
| 항공기 위치 (대체) | [adsb.lol](https://adsb.lol) | 현재 키 없음, 요청 한도는 서버 부하에 따라 달라짐 |
| 공항·활주로 | [OurAirports](https://ourairports.com/data/) | 퍼블릭 도메인 |
| 지도 타일 | 사용자가 고른 제공자 (`tools/make_tiles.py`) | 사전 다운로드를 허용하는 제공자·요금제만. 약관과 저작권 표기를 따르며, 표기는 지도 화면에 항상 표시합니다 |
| 지도 타일 (온라인, 선택) | [OpenStreetMap 타일 서버](https://operations.osmfoundation.org/policies/tiles/) | menuconfig 로 켤 때만. 화면에 보이는 타일만 받아 캐시, 미리 받기 금지, 과도한 사용 시 차단될 수 있음 |

- 이용 조건은 바뀔 수 있으니 사용 전에 각 사이트에서 확인하세요.
- Flightradar24 공식 API 는 유료 구독이 필요해(피더용 무료 API 없음) 쓰지 않습니다. 웹사이트 내부 피드도 쓰지 않습니다.
- 공개 ADS-B 데이터에는 출발/도착 공항(노선)과 항공편 번호가 없어 표시하지 않습니다.
- 지도 오른쪽 아래의 출처 표기(지도 저작권 + "Aircraft: adsb.fi")는 끌 수 없습니다.

## 준비물
- Waveshare ESP32-S3-Touch-LCD-7 (ESP32-S3-WROOM-1-N16R8). 8MB Flash 모듈은 [docs/01-environment.md](docs/01-environment.md) 참고
- 2.4GHz Wi-Fi
- 지도를 보려면 microSD 카드 (FAT32). 없어도 동작하며 지도 대신 격자와 위경도선을 그립니다
- PC 와 연결할 USB 케이블 (보드의 UART 포트)

## 설치

### 릴리스 파일로 (빌드 없이)
[Releases](https://github.com/jhkim0712/ESP32-S3-FlightRadar/releases) 에서 파일을 받아 [esptool](https://docs.espressif.com/projects/esptool/)로 기록합니다.
새 보드라면 한 파일로 충분합니다 (저장된 설정이 지워집니다):
```powershell
python -m esptool --chip esp32s3 -p COMx -b 460800 write-flash 0x0 flight_radar_full_16MB.bin
```
설정을 남기고 앱·공항 표·폰트만 바꾸려면 파일을 따로 기록합니다 (설정이 있는 NVS 영역 0x9000 은 건드리지 않음):
```powershell
python -m esptool --chip esp32s3 -p COMx -b 460800 write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB `
    0x0 bootloader.bin 0x8000 partition-table.bin 0xf000 ota_data_initial.bin 0x20000 flight_radar.bin 0xc20000 storage.bin
```

### 소스에서 빌드
ESP-IDF **v6.1 이상**이 필요합니다 (설치: [docs/01-environment.md](docs/01-environment.md)). EIM 으로 설치했다면 먼저 환경을 불러옵니다.
```powershell
. C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1   # 설치한 버전에 맞게
idf.py set-target esp32s3
idf.py menuconfig        # "Flight Radar Configuration": Wi-Fi, 기본 공항, 데이터 출처, 폴링 주기 (선택)
idf.py build
idf.py -p COMx flash monitor
```
`idf.py flash` 는 앱과 함께 `assets/`(폰트, 공항 표)로 만든 LittleFS 이미지도 기록합니다.
> `sdkconfig` 에는 Wi-Fi 비밀번호가 들어갈 수 있으므로 커밋하지 않습니다 (`.gitignore`).
> Windows(한글 로케일)에서는 `sdkconfig.defaults`, `Kconfig.projbuild`, `partitions*.csv`, `CMakeLists.txt` 에 한글을 쓰면 안 됩니다.

## 처음 켰을 때
1. 상태 표시줄 오른쪽 톱니바퀴 → **Wi-Fi** 에서 [검색]으로 네트워크를 고르고 비밀번호 입력 → [저장].
2. 기본 공항은 `RKSI`(인천)입니다. 상태 표시줄의 공항 이름을 탭해 바꿉니다.
3. 지도 타일을 넣으려면 아래 [지도 타일](#지도-타일-sd-카드)을 따릅니다.

## 화면 사용법
```
┌────────────────────────────────────────────────────────────────────┐
│ [Wi-Fi] RKSI Incheon International Airport   갱신 3초 전  12:34:56 KST [⚙] │
├────────────────────────────────────────────────┬───────────────────┤
│ 항공기 42대                                 [+] │  상세 패널         │
│      지도 + 항공기 아이콘·콜사인·항적          [-] │  (항공기를 탭하면) │
│      공항 마커 + 활주로                       [⌖] │                   │
│ 축척 막대        ⓒ 지도 저작권 / Aircraft: adsb.fi │                   │
└────────────────────────────────────────────────┴───────────────────┘
```
- **지도**: 드래그로 이동, 두 번 탭(그 지점 확대) 또는 [+]/[-] 로 줌 6–12, [⌖] 로 공항 중심과 기본 줌으로 복귀.
  이동이 멈추고 0.5초 뒤 새 화면 영역으로 항공기를 받습니다.
- **항공기 아이콘**: 진행 방향으로 회전하고, 색은 고도별입니다 — 지상 회색, 10,000 ft 미만 초록, 25,000 ft 미만 노랑,
  그 이상 파랑, 비상(스쿽 7500/7600/7700 또는 비상 상태) 빨강. 옆의 라벨은 콜사인(없으면 등록번호, 그것도 없으면 ICAO 주소)이며
  줌 7 이하에서는 숨깁니다. 응답에서 빠진 항공기는 2회 폴링 동안 반투명으로 남았다가 사라집니다.
- **움직임**: 폴링 사이에도 1초마다 위치를 외삽하고, 새 데이터가 오면 실제 위치로 맞춥니다 (최대 60초까지 외삽).
- **항적**: 항공기마다 최근 위치 20점을 옅은 선으로 그립니다 (웹 설정에서 끄기). 드래그하는 동안은 그리지 않습니다.
- **상세 패널**: 아이콘을 탭하면 선택 링과 함께 오른쪽에서 열립니다. 콜사인, 항공사, 기종, 등록번호, ICAO 주소, 고도(ft·m),
  속도(kt·km/h), 상승률, 방위, 스쿽, 비상 상태, 위치 출처, 마지막 수신. 갱신 뒤에도 같은 항공기를 따라가고, 응답에서 빠지면
  "수신 끊김"을 붙여 마지막 데이터를 유지합니다. 지도의 빈 곳을 탭하거나 [X] 로 닫습니다.
- **공항 바꾸기**: 상태 표시줄의 공항 이름 탭 → IATA(ICN) 또는 ICAO(RKSI) 입력 → [확인]. 기기의 공항 표(약 5,800곳)에서 찾으면
  지도가 이동하고, 없으면 오류를 보여 주고 이전 공항을 유지합니다. 최근 공항 5개는 버튼으로 바로 고릅니다.
- **상태 표시줄**: 마지막 갱신 시각 또는 오류("요청 한도 초과", "접근 거부", "데이터 연결 실패" 등)를 보여 줍니다.

## 설정
- **기기** (톱니바퀴): Wi-Fi, 공항 코드, 데이터 출처, 갱신 주기, 언어, 화면 회전(재부팅 후 적용), 웹 설정 주소와 PIN, 기기 정보
- **웹**: 같은 Wi-Fi 의 브라우저에서 `http://flight-radar.local` (안 되면 기기 설정 화면의 IP 주소). 기기 설정 화면 > **웹 설정**의
  6자리 PIN 을 입력합니다. 위 항목에 더해 최대 표시 항공기 수(가까운 순, 1–150), 기본 줌, 항적 표시, 화면 꺼짐 예약을 바꾸고,
  펌웨어 업데이트 확인/설치와 재시작을 할 수 있습니다. 상태 칸에는 펌웨어, Wi-Fi, 메모리, 항공기 데이터 상태
  (표시 수/화면 안 수, 요청 반경, 마지막 갱신·응답 코드, 멈춘 이유)가 나옵니다.
- **menuconfig** ("Flight Radar Configuration"): 위 항목의 기본값, 요청 반경 상한(`APP_MAX_RADIUS_NM`, 기본 120 NM),
  지도 저작권 기본 문구, OTA 저장소와 확인 주기

항공기 조회는 다음 경우 멈춥니다 (공개 API 부담을 줄이기 위해):
- 기기 설정 화면이 열려 있을 때 (상태 표시줄에 "갱신 멈춤"). 닫으면 바로 다시 받습니다 (이전 요청에서 5초 이상 지난 뒤).
- 화면 꺼짐 예약 시간. 백라이트를 끄고, 화면을 터치하면 마지막 터치 후 2분 동안 켜집니다 (그동안은 조회).
  첫 터치는 화면을 켜기만 하고 버튼을 누르지 않습니다. 시간 동기화 전에는 끄지 않습니다.
- Wi-Fi 가 끊겼을 때, 요청이 거부(400/404)되었을 때 (설정이나 지도 영역이 바뀌면 재개).

오류가 나면 429(요청 한도)는 10초부터 두 배씩 최대 5분, 401/403·5xx·통신 오류는 갱신 주기 이상 기다린 뒤 다시 시도하고,
마지막 데이터는 "오래됨" 표시와 함께 유지합니다.

## 지도 타일 (SD 카드)
지도는 PC 에서 만든 타일을 SD 카드(FAT32)의 `/tiles/{z}/{x}/{y}.bin`(256x256 RGB565 raw)에서 읽습니다
(기본 설정에서는 기기에서 네트워크·PNG 디코딩 없음). 타일이 없는 곳은 회색 격자와 위경도선만 그리고, 상태 표시줄에 "지도 타일 없음"을 한 번 알립니다.

**자세한 절차: [docs/03-map-tiles.md](docs/03-map-tiles.md)** — 준비, 범위 확인, QGIS 로 직접 그리기, 타일 서비스 이용, SD 카드 넣기, 문제 해결

- **권장(무료)**: QGIS 로 OpenStreetMap 데이터를 어두운 스타일로 그려 PNG 타일을 만든 뒤 `--src-dir` 로 변환합니다.
- **타일 서비스**: 요금제가 대량(오프라인) 다운로드를 허용하는 경우만 `--url` 로 받습니다. OpenStreetMap 공식 타일 서버
  (`tile.openstreetmap.org`)는 [사용 정책](https://operations.osmfoundation.org/policies/tiles/)상 금지라 스크립트가 거부합니다.
```powershell
py -m pip install pillow
py tools\make_tiles.py RKSI --dry-run --out D:\sd_tiles                       # 장수, 용량, 줌별 QGIS 범위
py tools\make_tiles.py RKSI --out D:\sd_tiles --src-dir D:\qgis_tiles `
    --attribution "(c) OpenStreetMap contributors, Natural Earth"
robocopy D:\sd_tiles F:\tiles /E /MT:8                                        # SD 카드 루트의 tiles 폴더로
```
- `attribution.txt` 첫 줄이 지도 오른쪽 아래에 항공기 데이터 출처와 함께 항상 표시됩니다 (ASCII 로, `©` 대신 `(c)`).
- RKSI 기준 줌 6–12, 반경 150 km 는 약 2,200장, 270MB 입니다. 카드는 부팅 때만 인식하므로 넣은 뒤 기기를 다시 켭니다.
- **온라인 타일(선택, 기본 꺼짐)**: menuconfig `Map → Fetch missing tiles from an online tile server` 를 켜면 SD 에 없는 타일을
  화면에 보일 때만 OpenStreetMap 에서 한 장씩 받아 SD 에 저장합니다 (빈 FAT32 카드 필요). OSM 타일 정책상 미리 받기·대량 받기는
  금지이고 개인 소량 사용만 적합합니다. 정책과 동작: [docs/03-map-tiles.md 8장](docs/03-map-tiles.md#8-기기에서-바로-받기-온라인-타일-선택)

## 공항 표와 폰트 (LittleFS)
`assets/` 폴더는 빌드 때 LittleFS 이미지(`storage.bin`)로 만들어집니다.
- `assets/airports.tsv`: `tools/make_airports.py` 가 OurAirports 의 `airports.csv`·`runways.csv` 로 만든 표
  (대형·중형 공항 + 정기편·IATA 코드가 있는 소형 공항, 약 5,800곳). 데이터를 새로 받으려면 (표준 라이브러리만 사용):
  ```powershell
  C:\Espressif\tools\python\v6.1.1\venv\Scripts\python.exe tools\make_airports.py
  ```
- `assets/fonts/`: 한글 폰트(Noto Sans KR 서브셋, SIL OFL 1.1, 라이선스 파일 포함). `tools/make_fonts.py` 로 다시 만듭니다 (`pip install fonttools`).
  폰트를 읽지 못하면 화면은 영어로 표시됩니다.

**OTA 업데이트는 앱만 바꿉니다.** 공항 표나 폰트를 갱신하려면 USB 로 `storage.bin` 을 기록합니다 (`idf.py flash` 또는 위 설치 명령).

## 펌웨어 업데이트 (OTA)와 릴리스
기기는 6시간마다 GitHub Release(`jhkim0712/ESP32-S3-FlightRadar`, menuconfig 의 OTA 메뉴에서 변경)의 최신 버전을 확인하고,
새 버전이 있으면 화면 팝업으로 알립니다 (웹 설정에서도 확인·설치 가능). 설치 후 60초 안에 멈추거나 재부팅되면 이전 펌웨어로
자동으로 되돌아갑니다.

릴리스 만들기: `version.txt` 를 올려 커밋하고 같은 버전의 태그를 push 합니다.
```powershell
git tag v0.1.0
git push origin v0.1.0
```
GitHub Actions(`.github/workflows/release.yml`)가 펌웨어와 단위 테스트 앱을 빌드하고 Release 에 `flight_radar.bin`(OTA),
`flight_radar_full_16MB.bin`(새 보드용 통합 이미지), 개별 이미지(`bootloader.bin`, `partition-table.bin`, `ota_data_initial.bin`,
`storage.bin`)를 올립니다. 펌웨어 버전은 태그에서 가져옵니다.

## 단위 테스트
순수 로직(ADS-B JSON 파서, 공항 표, Web Mercator, 항공기 추적·외삽, 최근 공항, 화면 꺼짐 시간, PNG 타일 디코더)은 하드웨어 없이
검증할 수 있게 분리되어 있고, `test/` 의 IDF Unity 앱이 `test/fixtures/` 의 응답·공항 표·PNG 예시로 확인합니다. 보드에서 실행합니다
(PNG 예시는 `test/fixtures/make_png_fixtures.py` 로 다시 만듭니다).
```powershell
cd test
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor     # 부팅하면 모든 테스트를 실행하고 결과를 출력
```

## 알려진 제한
- 노선(출발/도착 공항)과 항공편 번호는 공개 데이터에 없어 표시하지 않습니다.
- 핀치 줌은 없습니다 ([+]/[-], 두 번 탭, 드래그).
- 항공기 목록 탭은 아직 없습니다.
- 백라이트는 ON/OFF 만 됩니다 (밝기 조절 불가).
- 날짜변경선(경도 ±180°)을 넘는 화면 영역의 항공기 요청은 지원하지 않습니다.
- 지도 타일은 미리 받아 둔 범위만 보입니다. 온라인 타일(선택)을 켜도 처음 보는 곳은 한 장씩 받느라 채워지는 데 몇 초가 걸립니다.

## 폴더 구조
```
main/            진입점, menuconfig 항목(Kconfig.projbuild)
components/
  board/         핀 매핑, CH422G IO 확장기, RGB LCD, GT911 터치, SD 카드
  app_core/      공유 상태 모델 + 앱 이벤트
  storage/       LittleFS, NVS 설정, 최근 공항
  net/           Wi-Fi, SNTP, HTTPS 헬퍼
  map/           Web Mercator 좌표 변환, 항공기 추적 표(외삽·항적), 타일 캐시, SD 카드 타일 읽기 태스크, PNG 타일 디코더
  services/      adsb_client/adsb_parse (공개 ADS-B API), airport_db (공항 표), tile_fetch (온라인 타일),
                 net_worker (조회·폴링·OTA 확인·타일 받기 - HTTPS 직렬 처리)
  ota/           GitHub Release OTA
  ui/            LVGL 화면 (레이더 지도, 항공기 레이어, 상세 패널, 공항 입력, 설정, 상태 표시줄, 화면 꺼짐)
  web/           웹 설정 페이지 (HTTP 서버, REST API, mDNS)
assets/          LittleFS 이미지 내용 (공항 표, 한글 폰트)
docs/            설계 문서, 회로도, 데이터시트
test/            순수 로직 단위 테스트 앱 (IDF Unity) + 응답·공항 표 예시
tools/           make_fonts.py (한글 폰트 서브셋), make_airports.py (공항 표), make_tiles.py (지도 타일)
```

## 문서
- [개발 환경, 하드웨어, 라이브러리](docs/01-environment.md)
- [아키텍처](docs/02-architecture.md)
- [지도 타일 만들기 (PC)](docs/03-map-tiles.md)
- 작업 규칙과 전체 요구사항: [CLAUDE.md](CLAUDE.md)

하드웨어 연결, 빌드 설정, 공통 인프라(Wi-Fi, NTP, HTTPS, 설정, 웹 설정, OTA)는
[jhkim0712/ESP32-S3-Touch-LCD-7](https://github.com/jhkim0712/ESP32-S3-Touch-LCD-7) 스마트 디스플레이 프로젝트에서 가져왔습니다.
