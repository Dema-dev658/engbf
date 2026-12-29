# engbf v3.0 — Python-Level General-Purpose Language + Extended Brainfuck

**engbf v3.0.0**은 Python과 거의 동일한 문법/표준 라이브러리를 갖춘 **순수 C11 독립 실행 언어**이면서, 기존 v1/v2 영어 확장 Brainfuck 명령어(`RIGHT`, `LEFT`, `UP`, `DOWN`, `SHOW`, `ASK`, `LOOP`, `END`, `CALC`, `NOTE`, `READ`, `WEB`, `RUN`, `BOT`)를 **100% 하위 호환**으로 지원합니다.

## 주요 기능 (v3.0.0)
- **자료형/컬렉션**: `int`, `float`, `str`, `bool`(`True`/`False`), `None`, `list`(인덱싱, 슬라이싱, `append`, `pop`, `sort`), `dict`(`get`, `keys`, `values`, `items`, `pop`), `f-string`(`f"Hello {name}"`), 문자열 메서드(`.upper()`, `.lower()`, `.strip()`, `.split()`, `.replace()`, `.join()`)
- **변수/연산자**: `=`, `+=`, `-=`, `*=`, `/=`, 다중 할당(`a, b = 1, 2`), 산술(`+ - * / // % **`), 비교, 논리(`and or not`), 멤버십(`in`, `not in`)
- **제어문**: `if`/`elif`/`else`, `while`, `for x in iter`, `range(start, stop, step)`, `break`, `continue`, `pass`
- **함수/클래스**: `def func(a, b=10):`(기본값 인자, 재귀), `class Person:`(`__init__`, 속성, 메서드)
- **예외/모듈**: `try` / `except Exception as e` / `finally` / `raise`, `import mod` / `from mod import sym`
- **내장 함수/표준 라이브러리**: `print`, `input`, `len`, `type`, `int`, `float`, `str`, `bool`, `list`, `dict`, `range`, `abs`, `min`, `max`, `sum`, `round`, `open`, `system`, `os`, `json`, `time`, `random`, `math`, `http`(`get`/`post`), `web.serve(port, folder)` (WinSock2/POSIX 내장)
- **하위 호환 (v1/v2)**: `RIGHT`, `LEFT`, `UP`, `DOWN`, `SHOW`, `ASK`, `LOOP`, `END`, `CALC`, `NOTE`, `READ`, `WEB`, `RUN`, `BOT`

## 설치 및 업데이트 (Windows PowerShell)
```powershell
git clone https://github.com/Dema-dev658/engbf.git
cd engbf
git pull
.\install.ps1
```

## 실행 모드
```powershell
engbf --version
engbf examples\v3_python_demo.eb
engbf -c "print('Hello World!')"
engbf   # 대화형 REPL (engbf> / ...>, 종료: exit() 또는 quit())
```

## 수동 빌드
```bash
# Linux
gcc -std=c11 -O2 -Wall -Wextra src/*.c -lm -o engbf

# Windows (MinGW-w64)
gcc -std=c11 -O2 -Wall -Wextra -static src/*.c -lws2_32 -lm -o engbf.exe
```
