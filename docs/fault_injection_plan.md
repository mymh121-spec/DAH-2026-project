# 장애 주입 및 자동 검증

README의 Linux 빌드 후 저장소 루트에서 실행한다. 기본 시험은 모델과 관리자 권한 없이 일회용 루프백 포트와 임시 파일로 수행한다.

~~~sh
ctest --test-dir build --output-on-failure
python3 -m sil.faults
python3 -m unittest -v sil.faults.Faults.test_FI_011_replay
~~~

| ID | 자극 | 주요 판정 |
|---|---|---|
| FI-001 | 정상 송신 중단, 재개 | 타임아웃 이후 새 판단과 검토가 모두 필요 |
| FI-002 | CRC, JSON, 금지 필드, 초과 길이, 식별 불가 입력 | 귀속 가능한 오류 보류 및 미식별 입력 거절 |
| FI-003 | 반복과 역순 도착 | 기한 갱신 없이 만료 |
| FI-004 | 만료된 판단과 미래의 시각 | 가상 출력 비활성 |
| FI-005 | 대체 추론 워커 강제 종료와 60초 정지 요청 | 실패와 2초 기한 초과 시 보류 |
| FI-006 | 40개 TCP 연결을 미완성으로 유지 | 상한 초과 관측, UDP와 후속 TCP 응답 확인 |
| FI-007 | 데몬 강제 종료 후 같은 포트 재기동 | 세션 교체 및 이전 프레임 무효 |
| FI-008 | 0번 슬롯 판단 손상 | 1번 TCP 슬롯 정상 유지 |
| FI-009 | Heartbeat가 살아 있는 동안 판단 만료 | 판단 기한 사유로 보류 |
| FI-010 | TCP 프레임을 나눠 송신 | 완성한 요청에 정상 응답 |
| FI-011 | 정상 기록 두 번 재생, 결과 수정과 잘린 파일 재생 | 정상 2회 일치, 손상 사례 2회 거절 |
| FI-012 | 5개 송신 프로세스 동시 기동 | 전 슬롯 갱신 확인 |
| FI-013 | 명시적 보류, 낮은 신뢰도, 빈 허용 목록 | 로컬 정책 차단 |
| FI-014 | 모니터 조회 중 데몬 종료 | 전 슬롯 OFFLINE |
| FI-015 | 장애 시각 이전의 판단이 복구 중 도착 | 새 증거 보존, 과거 판단과 조기 검토 거절 |

## Linux 격리 시험

폐기 가능한 Linux 시험 호스트에서만 실행한다. vcan, sch_netem 모듈과 iproute2가 필요하다. 스크립트는 새 네트워크 네임스페이스 안에서만 루프백에 손실 100%, 지연 25ms와 중복 100%를 적용한다. vcan0에서 합성 Heartbeat를 받아 가상 슬롯에 전달하고 송신 중단도 확인한다. 실물 CAN 장치에 접근하지 않는다.

~~~sh
sudo modprobe vcan
sudo modprobe sch_netem
sudo bash sil/kernel_tests.sh
~~~

## 분석 도구와 모델

~~~sh
cppcheck --std=c++17 --enable=warning,performance,portability --error-exitcode=1 daemon/{main,trace,wire}.cpp
clang-tidy -p build --warnings-as-errors='*' daemon/{main,trace,wire}.cpp
for san in address,undefined thread; do
  cmake -S . -B "build-$san" -DSANITIZER="$san" -DCMAKE_CXX_COMPILER=clang++
  cmake --build "build-$san" -j 2
  UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir "build-$san" --output-on-failure
done
~~~

검사 대상은 C++ 빌드와 해당 실행 경로다. Rust 라이브러리는 별도 Cargo 빌드와 Clippy, 단위 시험으로 확인한다. Valgrind가 설치된 환경에서는 `bash sil/profile.sh memory`로 단위 시험의 메모리 오류를 검사한다. `perf` 이벤트에 접근할 수 있는 Linux 환경에서는 `bash sil/profile.sh cpu 30`으로 Python 부하 생성기와 하위 데몬 전체의 CPU 이벤트를 측정한다. 이 값과 데몬 단독 CPU 비율을 구분한다.

CI의 [formal 작업](../.github/workflows/sil.yml)은 SHA-256을 확인한 TLA+ 도구 모음 v1.7.4를 사용한다. 같은 도구를 runtime/tla2tools.jar에 둔 경우 아래와 같이 실행한다.

~~~sh
(cd formal && java -XX:+UseParallelGC -cp ../runtime/tla2tools.jar tlc2.TLC -workers 1 -metadir ../runtime/tlc Safety.tla)
~~~

C++의 EnumeratedEventSequences는 길이 6, 이벤트 7종의 117,649개 순서를 검사한다. TLC와 이 시험은 서로 다른 추상화와 입력 범위를 다룬다. 둘 다 실물 안전성의 증명이 아니다.
