# ESP32-S3 Flight Radar

[Waveshare ESP32-S3-Touch-LCD-7](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-7)(7인치 800x480 RGB LCD, GT911 터치,
8MB Octal PSRAM, 16MB Flash)에서 동작하는 **공항 주변 실시간 항공기 레이더** 펌웨어입니다.
공항 코드(IATA `ICN` / ICAO `RKSI`)를 입력하면 그 공항을 중심으로 지도를 띄우고, 키 없이 쓰는 공개 ADS-B 네트워크
([adsb.fi open data](https://github.com/adsbfi/opendata), 대체: [adsb.lol](https://adsb.lol))에서 화면 영역 안의 항공기를 받아
아이콘과 콜사인으로 표시합니다. 공항 정보는 [OurAirports](https://ourairports.com/data/)(퍼블릭 도메인) 데이터로 만든 표를 기기에 내장합니다.

## 데이터 출처와 이용 조건
| 데이터 | 출처 | 조건 |
|---|---|---|
| 항공기 위치 (기본) | [adsb.fi open data](https://github.com/adsbfi/opendata) | **개인·비상업 용도만**, 1초에 1회 이하, 출처(adsb.fi)와 홈페이지 링크 표기 필수. 지도 화면에 항상 표시합니다 |
| 항공기 위치 (대체) | [adsb.lol](https://adsb.lol) | 현재 키 없음, 요청 한도는 서버 부하에 따라 달라짐 |
| 공항·활주로 | [OurAirports](https://ourairports.com/data/) | 퍼블릭 도메인 |
| 지도 타일 | 사용자가 고른 제공자 (`tools/make_tiles.py`) | 사전 다운로드를 허용하는 제공자·요금제만. 약관과 저작권 표기를 따르며, 표기는 지도 화면에 항상 표시합니다 |

Flightradar24 공식 API 는 유료 구독이 필요해(피더용 무료 API 없음) 사용하지 않습니다.
출발/도착 공항(노선)은 공개 ADS-B 데이터에 없어 표시하지 않습니다.

하드웨어 연결, 빌드 설정, 공통 인프라(Wi-Fi, NTP, HTTPS, 설정, 웹 설정, OTA)는
[jhkim0712/ESP32-S3-Touch-LCD-7](https://github.com/jhkim0712/ESP32-S3-Touch-LCD-7) 스마트 디스플레이 프로젝트에서 가져왔습니다.

## 진행 상황
- [x] 1단계 정리: 기반 프로젝트의 사진/날씨/주가/음악 기능 삭제, 이벤트·설정·Kconfig 정리, 빈 레이더 화면 + 상태 표시줄 + 설정 화면 + 웹 설정
- [x] 2단계 데이터 클라이언트 (공개 ADS-B API 폴링, OurAirports 공항 표, 오류 코드 처리, 파서 테스트)
- [x] 3단계 지도 (Web Mercator 좌표 변환, SD 카드 타일, 드래그·줌, 공항·활주로 표시, 축척 막대)
- [x] 4단계 항공기 레이어 (아이콘 회전·색상, 1초 외삽, 사라짐 처리, 항적)
- [x] 5단계 상호작용 (공항 입력 화면, 최근 공항, 항공기 선택·상세 패널. 목록 탭은 아직 없음)
- [x] 6단계 폴링 제어(설정 화면·화면 꺼짐 시 중지) + 웹 설정 상태 표시
- [ ] 7단계 마무리 (OTA 저장소, 문서, 릴리스)

## 빌드 및 플래시
ESP-IDF **v6.1 이상**이 필요합니다. EIM(ESP-IDF Installation Manager)으로 설치했다면 먼저 환경을 불러옵니다.
```powershell
. C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1   # 설치한 버전에 맞게
idf.py set-target esp32s3
idf.py menuconfig        # "Flight Radar Configuration": Wi-Fi, 기본 공항, 데이터 출처, 폴링 주기
idf.py build
idf.py -p COMx flash monitor
```
> `sdkconfig` 에는 Wi-Fi 비밀번호가 들어갈 수 있으므로 커밋하지 않습니다 (`.gitignore`).
> Windows(한글 로케일)에서는 `sdkconfig.defaults`, `Kconfig.projbuild`, `partitions*.csv`, `CMakeLists.txt` 에 한글을 쓰면 안 됩니다.

## 설정
- **기기**: 상태 표시줄의 톱니바퀴 → Wi-Fi(검색), 공항 코드, 데이터 출처, 갱신 주기, 언어, 화면 회전
- **웹**: 같은 Wi-Fi 의 브라우저에서 `http://flight-radar.local` (안 되면 기기 설정 화면의 IP 주소).
  기기 설정 화면 > **웹 설정**에 표시된 6자리 PIN 을 입력합니다. 위 항목에 더해 최대 표시 항공기 수,
  기본 줌, 항적 표시, 화면 꺼짐 예약을 바꿀 수 있고, 펌웨어 업데이트 확인/설치와 재시작도 할 수 있습니다.
  상태 칸에는 펌웨어, Wi-Fi, 메모리, 항공기 데이터 상태(표시 수/화면 안 수, 요청 반경, 마지막 갱신·응답 코드, 멈춘 이유)가 나옵니다.

항공기 조회는 다음 경우 멈춥니다 (공개 API 부담을 줄이기 위해):
- 기기 설정 화면이 열려 있을 때 (상태 표시줄에 "갱신 멈춤"). 닫으면 바로 다시 받습니다(이전 요청에서 5초 이상 지난 뒤).
- 화면 꺼짐 예약 시간 (웹 설정). 백라이트를 끄고, 화면을 터치하면 마지막 터치 후 2분 동안 켜집니다(그동안은 조회).
  첫 터치는 화면을 켜기만 하고 버튼을 누르지 않습니다. 시간 동기화 전에는 끄지 않습니다.
- Wi-Fi 가 끊겼을 때, 요청이 거부(400/404)되었을 때 (설정이나 지도 영역이 바뀌면 재개).

## 폴더 구조
```
main/            진입점, menuconfig 항목(Kconfig.projbuild)
components/
  board/         핀 매핑, CH422G IO 확장기, RGB LCD, GT911 터치, SD 카드
  app_core/      공유 상태 모델 + 앱 이벤트
  storage/       LittleFS, NVS 설정
  net/           Wi-Fi, SNTP, HTTPS 헬퍼
  map/           Web Mercator 좌표 변환, 항공기 추적 표(외삽·항적), 타일 캐시, SD 카드 타일 읽기 태스크
  services/      adsb_client/adsb_parse (공개 ADS-B API), airport_db (공항 표), net_worker (조회·폴링·OTA 확인 - HTTPS 직렬 처리)
  ota/           GitHub Release OTA
  ui/            LVGL 화면 (레이더, 설정, 상태 표시줄)
  web/           웹 설정 페이지 (HTTP 서버, REST API, mDNS)
docs/            설계 문서
test/            파서·좌표 단위 테스트 앱 (IDF Unity) + 응답·공항 표 예시
tools/           make_fonts.py (한글 폰트 서브셋), make_airports.py (공항 표), make_tiles.py (지도 타일)
```

## 공항 표 (LittleFS)
`assets/airports.tsv` 는 `tools/make_airports.py` 가 OurAirports 의 `airports.csv`·`runways.csv` 로 만든 표입니다
(대형·중형 공항 + 정기편·IATA 코드가 있는 소형 공항, 약 5,800곳). 데이터를 새로 받으려면:
```powershell
C:\Espressif\tools\python\v6.1.1\venv\Scripts\python.exe tools\make_airports.py   # 표준 라이브러리만 사용
```

## 지도 타일 (SD 카드)
지도는 PC 에서 미리 받아 RGB565 raw 로 변환한 타일을 SD 카드(FAT32)의 `/tiles/{z}/{x}/{y}.bin` 에서 읽습니다.
타일이 없는 곳은 회색 격자와 위경도선만 그립니다. 타일 제공자는 직접 고르되 **오프라인 저장(사전 다운로드)을 허용하는
제공자와 요금제**를 써야 합니다. OpenStreetMap 공식 타일 서버(`tile.openstreetmap.org`)는
[사용 정책](https://operations.osmfoundation.org/policies/tiles/)상 대량 다운로드가 금지되어 스크립트가 거부합니다.
항공기 아이콘이 잘 보이도록 어두운 스타일을 권장합니다.
```powershell
pip install pillow
$env:TILE_API_KEY = "..."      # 명령 기록에 키를 남기지 않도록 환경 변수로
python tools\make_tiles.py RKSI --dry-run --out F:\tiles                       # 장수와 용량만 확인
python tools\make_tiles.py RKSI --zoom 6-12 --radius-km 150 --out F:\tiles `
    --url "https://<provider>/<style>/{z}/{x}/{y}.png?key={key}" `
    --attribution "<제공자가 요구하는 저작권 문구>"
```
- 결과: `F:\tiles\{z}\{x}\{y}.bin` (256x256x2 = 131,072 바이트) 과 `attribution.txt`. `F:\tiles` 를 SD 카드 루트의 `tiles` 폴더로 둡니다.
- `attribution.txt` 첫 줄이 지도 오른쪽 아래에 항공기 데이터 출처와 함께 표시됩니다 (없으면 menuconfig 의 `APP_MAP_ATTRIBUTION`).
- RKSI 기준 줌 6–12, 반경 150 km 는 약 2,200장, 270MB 입니다. 이미 받은 타일은 건너뛰므로 중단 후 다시 실행하면 이어 받습니다.
- `--brightness`, `--saturation`, `--contrast` 로 밝기·채도를 조절할 수 있고, 요청 간격은 `--delay`(기본 0.2초)입니다.
- 공항 표에 없는 곳은 `--lat --lon` 으로 중심을 줍니다.

지도 조작: 드래그로 이동, 두 번 탭 또는 [+]/[-] 로 줌(6–12), 과녁 버튼으로 공항 중심 복귀.

항공기 표시:
- 비행기 아이콘은 진행 방향(track)으로 회전하고, 색은 고도별입니다: 지상 회색, 10,000 ft 미만 초록, 25,000 ft 미만 노랑, 그 이상 파랑.
  스쿽 7500/7600/7700 이거나 비상 상태이면 빨강입니다.
- 아이콘 옆 라벨은 콜사인(없으면 등록번호, 그것도 없으면 ICAO 주소)이며 줌 7 이하에서는 숨깁니다.
- 폴링 사이에도 1초마다 속도·방향으로 위치를 외삽해 아이콘을 옮기고, 새 데이터가 오면 실제 위치로 맞춥니다.
  그래서 갱신 주기를 길게(기본 10초) 잡아도 움직임이 이어집니다. 외삽은 최대 60초까지만 합니다.
- 응답에서 빠진 항공기는 2회 폴링 동안 반투명으로 남았다가 사라집니다.
- 항적은 항공기마다 최근 위치 20점을 옅은 선으로 그립니다(웹 설정의 항적 표시로 끄기). 드래그 중에는 그리지 않습니다.
- 아이콘을 탭하면 선택 링이 생기고 오른쪽에서 상세 패널이 열립니다: 콜사인, 항공사, 기종, 등록번호, ICAO 주소, 고도(ft·m),
  속도(kt·km/h), 상승률, 방위, 스쿽, 비상 상태, 위치 출처, 마지막 수신. 비상(스쿽 7500/7600/7700 등)이면 빨간색입니다.
  갱신 뒤에도 같은 항공기를 계속 따라가고, 응답에서 빠지면 마지막 데이터에 "수신 끊김"을 붙여 둡니다.
  지도의 빈 곳을 탭하거나 [X] 로 닫습니다.

공항 바꾸기: 상태 표시줄의 공항 이름을 탭하면 입력 화면이 열립니다. IATA(ICN) 또는 ICAO(RKSI) 코드를 입력하고 [확인].
기기에 내장된 공항 표에서 찾으면 지도가 그 공항으로 이동하고, 없으면 오류를 보여 주고 이전 공항을 유지합니다.
최근에 찾은 공항 5개는 버튼으로 바로 고를 수 있습니다.
FPS 를 확인하려면 menuconfig 에서 `CONFIG_LV_USE_SYSMON` 을 잠시 켭니다.

## 폰트 (LittleFS)
`assets/` 폴더는 빌드 때 LittleFS 이미지로 만들어져 `idf.py flash` 로 함께 기록됩니다 (storage 파티션을 덮어씀).
한글 폰트(Noto Sans KR 서브셋)는 `tools/make_fonts.py` 로 다시 만들 수 있습니다 (`pip install fonttools`). SIL OFL 1.1 이며
라이선스 파일이 `assets/fonts/` 에 있습니다.

## 펌웨어 업데이트 (OTA)
기기는 6시간마다 GitHub Release 의 최신 버전을 확인하고, 새 버전이 있으면 화면 팝업으로 알립니다. 설치 후 60초 안에 기기가
멈추거나 재부팅되면 이전 펌웨어로 자동으로 되돌아갑니다. `version.txt` 를 올려 커밋한 뒤 같은 버전의 태그(`v0.1.0` 등)를 push 하면
GitHub Actions 가 빌드해 Release 에 `flight_radar.bin` 등을 올립니다. 확인할 저장소는 menuconfig 의 OTA 메뉴에서 정합니다.

## 문서
- [개발 환경, 하드웨어, 라이브러리](docs/01-environment.md)
- [아키텍처](docs/02-architecture.md)
- 작업 규칙과 전체 요구사항: [CLAUDE.md](CLAUDE.md)
