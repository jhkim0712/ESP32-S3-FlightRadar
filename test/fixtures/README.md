# FR24 API 응답 예시 (파서 테스트용)

| 파일 | 출처 |
|---|---|
| `airport_essa_full.json`, `positions_full.json`, `usage_24h.json`(앞 1줄), `error_401/402/404/429.json` | 공식 OpenAPI 사양(`https://fr24api.flightradar24.com/documentation/Flightradar24-API.yaml`)의 example 그대로 |
| `airport_edge.json`, `airport_no_coords.json`, `positions_edge.json`, `positions_empty.json`, `positions_bad_data.json`, `usage_24h.json`(나머지 줄) | 직접 만든 예외 사례: 빠진 필드, null, 범위 밖 값, 긴 문자열, 숫자 스쿽, 타임존 오프셋 |

실제 응답(sandbox 포함)을 추가할 때는 토큰이 들어 있지 않은지 확인한다.
