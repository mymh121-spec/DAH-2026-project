# DSIL v1 통신 규격

테스트 호스트 전용 바이너리 프레임이다. 다중 바이트 정수는 부호 없는 네트워크 바이트 순서다. [Python 참조 구현](../sil/client.py)과 [C++ 수신기](../daemon/wire.cpp)를 함께 변경한다.

| 바이트 | 필드 | 규칙 |
|---|---|---|
| 0–3 | magic | ASCII DSIL |
| 4 | version | 1 |
| 5 | kind | 조회 0, Heartbeat 1, 판단 2, 검토 3 |
| 6 | slot | 0 UavLowValue, 1 UavHighValue, 2 UgvWheeled, 3 UgvHalfTrack, 4 UgvTracked |
| 7 | flags | 0 |
| 8–15 | epoch | 시작마다 새로 생성하는 64비트 세션 값 |
| 16–23 | seq | 슬롯별 증가 순번. 데이터와 검토가 공유하며 1부터 시작 |
| 24–31 | sent | 단조 시각 µs. 판단은 관측 요청이 시작된 시각 |
| 32–33 | ttl | ms. Heartbeat·검토 1–500, 판단 1–2,000 |
| 34–35 | size | 본문 바이트 수 0–4,096 |
| 36–39 | crc | 0–35번 바이트와 본문을 이어서 계산한 zlib CRC32 |
| 40 이후 | payload | 판단은 UTF-8 [스키마 v1 JSON](../schemas/decision.schema.json), 나머지는 빈 본문 |

**조회**는 epoch, seq, sent, ttl, size를 0으로 둔다. 0번 슬롯의 예제는 `4453494c01000000000000000000000000000000000000000000000000000000000000009bb27f31`이다. 응답의 epoch와 seq로 송신기를 초기화한다. 슬롯별 송신 주체는 하나로 둔다. 재시작해 세션이 바뀌면 새로 조회한다.

**전송**은 UDP 데이터그램 하나 또는 TCP 연결당 프레임 하나를 사용한다. TCP는 헤더와 본문 분할 수신을 지원한다. 빈 연결, 1초 내에 완성되지 않은 TCP 요청은 폐기하며 생존 시간을 갱신하지 않는다. 데이터그램의 길이 초과, 유효한 세션과 슬롯을 가진 손상 프레임은 보류한다. 세션과 슬롯을 식별할 수 없는 오류는 특정 플랫폼을 임의로 중지하지 않고 거부한다.

**응답**은 줄바꿈으로 끝나는 JSON이다. `result`는 해당 요청 처리 결과, `state`와 `reason`은 유지되는 상태와 그 사유다. `OK`만으로 가상 동작을 허용하지 않는다. `virtual_control_enabled`는 NORMAL에서만 참이고 `hardware_io_enabled`는 항상 거짓이다. `late_us`와 `expiries`는 해당 슬롯 값이다. `busy`, `rejected`, `queue_peak`, `trace_lost`, `missed_ticks`, `jitter_max_us`는 데몬 전체 값이다. 귀속할 수 없는 오류는 `result`만 돌려준다.

CRC와 세션은 우발적 손상과 이전 실행의 메시지를 구분한다. 로컬 사용자 인증이나 위조 방지는 제공하지 않는다. 신뢰하는 단일 호스트 SIL에서만 사용한다.
