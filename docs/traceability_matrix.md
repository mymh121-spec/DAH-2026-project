# 요구사항과 검증 추적표

| 요구사항 | 구현 | 자동 시험 |
|---|---|---|
| SSR-001 | [세션과 초기화](../daemon/main.cpp) | BootAndReview, FI-007, FI-014 |
| SSR-002 | [시간·만료](../daemon/safety.hpp) | DeadlineWinsTies, IndependentDecisionExpiry, FI-001, FI-009, netem, vcan |
| SSR-003 | [프레임 검사](../daemon/wire.cpp), [순서 검사](../daemon/safety.hpp) | DuplicatesDoNotRefresh, PreFaultPacketCannotEraseNewEvidence, FI-003, FI-004, FI-015 |
| SSR-004 | [스키마](../schemas/decision.schema.json), [Rust 정책](../src/lib.rs), [응답](../daemon/main.cpp) | local_gate_cannot_be_widened, test_all_platforms_and_severities_have_consistent_commands, FI-002, FI-012 |
| SSR-005 | [Rust SIL 정책](../src/sil.rs), [별도 프로세스](../sil/scenario.py) | HoldAndStale, local_gate_cannot_be_widened, FI-005, FI-013 |
| SSR-006 | [검토](../daemon/safety.hpp), [TLA+](../formal/Safety.tla) | LateReviewCannotResume, EnumeratedEventSequences, NoAutoResume, FI-001, FI-015 |
| SSR-007 | [수신](../daemon/main.cpp), [기록 큐](../daemon/trace.hpp) | CapacityAndWrap, ConcurrentOrder, Attribution, FI-002, FI-006, FI-010 |
| SSR-008 | [슬롯 분리](../daemon/main.cpp) | FI-008, FI-012, ARM64 FI-008 |
| SSR-009 | [기록 및 재생](../daemon/trace.cpp) | FI-011, ARM64 FI-011 |
| SSR-010 | [상태 조회](../sil/monitor.py), [표시](../sil/index.html) | FI-014, [브라우저 확인](../sil/dashboard_check.py) |

[C++ 단위 시험](../daemon/tests.cpp), [장애 시험](../sil/faults.py), [기존 회귀 시험](../tests/test_regressions.py), [커널 통합 시험](../sil/kernel_tests.py)을 변경할 때 시험 이름과 이 표를 함께 갱신한다. GitHub Actions의 SIL 실행별 `sil-report`에는 장애 시험 HTML, 대시보드 화면과 벤치마크 JSON이 있다. `long-soak`는 별도 연속 부하 시험 결과다.
