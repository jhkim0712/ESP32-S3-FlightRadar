# 파서 테스트용 데이터

| 파일 | 내용 |
|---|---|
| `adsb_point.json` | adsb.fi `/api/v3/lat/../lon/../dist/..` 응답 형식(readsb / ADSBexchange v2). 첫 두 항목은 실제 응답 형식을 따랐고, 나머지는 직접 만든 예외 사례: 지상 차량·관제탑, `alt_baro: "ground"`, TIS-B(`~` 주소), MLAT, 비상 스쿽, 빠진 필드, 잘못된 주소·좌표, 범위 밖 값, 긴 콜사인 |
| `adsb_empty.json`, `adsb_bad_ac.json`, `adsb_error.json` | 빈 응답, `ac` 가 배열이 아님, 오류 본문 |
| `airports_sample.tsv` | `tools/make_airports.py` 출력 형식(OurAirports, 퍼블릭 도메인). 앞 세 줄은 실제 출력, 뒤는 예외 사례 |
