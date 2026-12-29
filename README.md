# English Extended Brainfuck (`engbf`)

**engbf**는 Brainfuck을 읽기 쉬운 영어 명령어로 바꾸고, 계산(`CALC`), 메모(`NOTE`/`READ`), 웹 페이지 생성(`WEB`), 외부 봇 실행(`RUN`), Discord 웹훅 전송(`BOT`) 기능을 추가한 순수 C11 기반 언어입니다.

**engbf** replaces Brainfuck symbols with readable English commands and adds practical built-in commands for arithmetic, notes, HTML generation, running external scripts, and sending Discord webhooks.

---

## 설치 방법 (Installation)

### Windows (PowerShell 원클릭 설치)
저장소를 클론하거나 압축을 푼 뒤, `engbf` 폴더에서 PowerShell을 열고 아래 명령어를 실행하세요.

```powershell
Set-ExecutionPolicy -Scope CurrentUser RemoteSigned
.\install.ps1
```

설치가 끝나면 **새 PowerShell 또는 VS Code 터미널**을 열고 확인합니다.

```powershell
engbf --version
```

제거하려면:
```powershell
.\uninstall.ps1
```

### Linux / macOS (또는 수동 빌드)
```bash
gcc -std=c11 -O2 -Wall -Wextra src/engbf.c -o engbf.exe
./engbf.exe --version
```

---

## 명령어 표 (Command Reference)

모든 명령어는 **대소문자를 구분하지 않습니다** (`right` = `RIGHT`). `#` 뒤는 한 줄 주석입니다.

### 기본 명령어 (Basic Brainfuck Commands)
| 명령어 | 설명 (KR) | Description (EN) |
|---|---|---|
| `RIGHT` | 메모리 포인터 오른쪽으로 이동 (총 30,000칸) | Move pointer right (30,000 cells) |
| `LEFT` | 메모리 포인터 왼쪽으로 이동 | Move pointer left |
| `UP` | 현재 칸 값 +1 | Increment current cell |
| `DOWN` | 현재 칸 값 -1 | Decrement current cell |
| `SHOW` | 현재 칸 값을 ASCII 문자로 출력 | Print current cell as ASCII char |
| `ASK` | 문자 1개를 입력받아 현재 칸에 저장 | Read 1 char into current cell |
| `LOOP` | 현재 칸이 0이 아니면 `END`까지 반복 | Loop while current cell != 0 |
| `END` | `LOOP`의 끝 | End of `LOOP` block |

### 확장 명령어 (Extended Commands)
문자열 인자는 큰따옴표(`"..."`)로 감쌉니다. (`\n`, `\t`, `\"`, `\\` 지원)

| 명령어 | 문법 | 설명 |
|---|---|---|
| `CALC` | `CALC "수식"` | 사칙연산(`+`, `-`, `*`, `/`, 괄호) 계산 결과 출력 |
| `NOTE` | `NOTE "파일명" "내용"` | 파일 생성 및 한 줄 이어쓰기 |
| `READ` | `READ "파일명"` | 파일 내용 출력 |
| `WEB` | `WEB "파일명" "HTML내용"` | HTML 파일 생성 및 완료 메시지 출력 |
| `RUN` | `RUN "명령어"` | 외부 프로그램/스크립트(Python, Node.js 등) 실행 및 종료 코드 출력 |
| `BOT` | `BOT "웹훅URL" "메시지"` | `curl`을 호출해 Discord 웹훅 메시지 전송 |

---

## CLI 옵션 (CLI Options)
```text
engbf <파일.eb>     # .eb 파일 실행
engbf --version     # 버전 출력 (engbf 1.0.0)
engbf --help        # 도움말 및 명령어 목록 출력
```

---

## 예제 코드 (Example)
```text
# 계산 및 메모
CALC "(10 + 20) * 3 - 6 / 2"
NOTE "memo_test.txt" "첫 번째 메모"
READ "memo_test.txt"

# HTML 생성
WEB "index_demo.html" "<h1>Hello from engbf!</h1>"

# 루프로 문자 'A' 출력
UP UP UP UP UP UP
LOOP
    RIGHT
    UP UP UP UP UP UP UP UP UP UP
    LEFT
    DOWN
END
RIGHT
UP UP UP UP UP
SHOW
```

실행:
```bash
engbf examples/demo.eb
engbf examples/bot_runner.eb
```
