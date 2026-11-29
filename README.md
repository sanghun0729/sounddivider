# Sound Divider

Windows에서 게임과 디스코드 소리를 이어폰 하나로 듣는 2채널 믹서입니다. 게임 전용 10밴드 EQ, 채널별 볼륨, 게임·채팅 밸런스를 실시간으로 조절합니다.

![Sound Divider에서 발소리 프리셋을 선택한 화면](docs/mixer.png)

## 실행

1. [최신 릴리스](https://github.com/sanghun0729/sounddivider/releases/latest)에서 **SoundDivider.exe**를 받아 쓰기 가능한 폴더에 놓습니다. Windows 10(1803 이상)·11 x64용입니다.
2. **가상 오디오 설치**를 누릅니다. 두 호환 장치가 있으면 이름과 게임·채팅 입력을 바로 설정합니다. 없으면 Sound Divider가 동의를 받은 뒤 VB-Audio 공식 서버에서 Voicemeeter Banana를 내려받아 해시를 확인합니다. Windows 관리자 승인을 하면 설치를 자동으로 진행합니다. 설치 후 PC를 재시작하고 Sound Divider를 열면 두 장치의 이름과 입력 선택을 마칩니다. Voicemeeter는 후원형 소프트웨어입니다. [VB-Audio 안내 및 후원](https://www.voicemeeter.com/)
3. 게임 또는 Windows 기본 출력을 **virtual audio(game)**, 디스코드의 음성 및 비디오 출력을 **virtual audio(chat)**으로 지정합니다. Windows는 이름 뒤에 드라이버 제조사를 표시할 수 있습니다. 다른 가상 장치 두 개를 이미 사용한다면 직접 선택해도 됩니다.
4. Sound Divider의 **출력 장치**에서 실제 스피커나 이어폰을 선택하고 **믹싱 시작**을 누릅니다.

재부팅 후 자동으로 들으려면 첫 믹싱 시작 후 **Windows 로그인 시 자동 실행**과 **앱 실행 시 자동 믹싱 시작**을 모두 체크하세요. 전자만 켜면 로그인할 때 앱이 열리고, 후자만 켜면 직접 앱을 열 때 자동으로 믹싱합니다. 두 옵션은 기본으로 꺼져 있습니다. 자동 믹싱은 저장한 장치 세 개를 최대 1분간 기다립니다. 이후 장치를 연결했다면 **새로 고침 → 믹싱 시작**을 누르세요.

가상 장치의 소리는 Sound Divider가 직접 이어폰으로 보냅니다. Voicemeeter 등 다른 믹서에서 같은 소리를 이어폰으로 보내고 있다면 그 경로를 끄면 이중 재생을 피할 수 있습니다.

## 조절

- **게임 EQ**는 32 Hz부터 16 kHz까지 대역별로 ±12 dB 조절할 수 있습니다. 플랫, 저음 강조, 발소리 중 하나를 고르거나 각 슬라이더를 직접 움직이세요. EQ 버튼으로 조정 전후를 비교할 수 있습니다. 프리셋은 이 프로젝트에서 정한 값입니다.
- **게임·채팅 볼륨**은 각각 0–200%입니다. 기본값 100%는 원래 레벨이고 200%는 신호 진폭을 두 배(+6.02 dB)로 만듭니다. 두 신호의 합이 최대 출력 레벨을 넘으면 피크가 잘릴 수 있습니다. 밸런스 중앙은 두 볼륨을 그대로 사용하고 양 끝에서는 한쪽 채널만 들립니다.
- **원음 재생**에는 플랫 또는 EQ 꺼짐, 볼륨 100%, 밸런스 중앙을 사용합니다. 이때 게임 EQ는 스테레오 PCM 샘플을 그대로 통과시킵니다. 믹서는 실제 출력 장치의 Windows 공유 모드 샘플레이트를 사용합니다. 가상 장치와 실제 장치의 기본 형식을 같은 스테레오 샘플레이트로 맞추면 불필요한 변환을 줄일 수 있습니다. Windows 음장 효과, Bluetooth 코덱, 서로 다른 장치 클록은 최종 출력에 영향을 줍니다.
- 장치 선택은 믹싱 시작 시 저장합니다. EQ와 볼륨은 창을 닫을 때 저장합니다. 이전 Buds Mixer 설정도 같은 위치인 `%LOCALAPPDATA%\BudsMixer\settings.ini`에서 읽습니다.

## 빌드와 검증

Windows에서 Visual Studio C++ Build Tools와 Windows SDK를 설치한 후 `build.cmd`를 실행합니다. 실행 파일은 `build\SoundDivider.exe`에 생성됩니다.

`build.cmd test`는 EQ의 대역별 이득, 스테레오 분리, 바이패스와 실제 Windows 루프백을 검증합니다. 루프백 테스트는 Voicemeeter Input, AUX Input, VAIO3 Input 세 가상 재생 장치에 테스트음을 사용합니다. 테스트 실행 파일에서 DSP 검사만 수행하려면 `build\verify.exe --dsp`를 실행하세요.

## 클라이언트 업데이트

v0.3.1부터 앱을 시작하면 GitHub Releases에서 서명된 최신 버전 정보를 확인합니다. 새 버전이 있으면 현재 버전과 새 버전을 표시합니다. **예**를 누르면 해당 버전의 실행 파일을 GitHub에서 받아 SHA-256과 제품 버전을 확인하고 믹서를 재시작합니다. **아니요**를 누르면 파일을 받지 않고 다음 실행 때 다시 확인합니다. 인터넷 연결 없이도 믹서를 사용할 수 있습니다.

v0.3.0 사용자는 기존 노트북 서버에 연결되면 시작 시 업데이트를 받을 수 있습니다. 외부 네트워크에서 v0.3.0을 사용하거나 v0.2.0을 사용하는 경우에는 한 번만 앱을 닫고 기존 파일을 최신 실행 파일로 교체하세요. 이후부터는 GitHub 계정이나 노트북 연결 없이 업데이트를 받을 수 있습니다. [최신 실행 파일 다운로드](https://github.com/sanghun0729/sounddivider/releases/latest/download/SoundDivider.exe)

## 노트북에서 새 버전 배포

프로젝트 경로는 `D:\Codex\SoundDivider`입니다. 노트북은 릴리스 서명과 게시에 사용합니다. 로그인 시 실행되는 `distribution\server.py`는 v0.3.0 클라이언트의 전환용 다운로드를 제공합니다.

1. `version.h`의 버전을 올리고 `release-notes/<버전>.md`에 실제 사용자 변경 사항을 한국어 글머리표로 적습니다. GitHub 릴리스 초안에 이미 작성한 노트나 `-NotesFile`로 지정한 파일도 사용할 수 있습니다. `build.cmd test`로 검증한 코드를 `main`에 커밋·푸시합니다.
2. 이 노트북에서 `.\distribution\publish.ps1`을 실행합니다. 태그와 GitHub Release 초안을 만들고 실행 파일, 서명된 `manifest`, CycloneDX 1.6 SBOM을 올린 뒤 릴리스를 공개합니다. 구버전용 로컬 목록도 갱신합니다. 배포 스크립트는 로그인 없이 GitHub 최신 목록을 읽고 해당 버전의 실행 파일과 SBOM 해시를 검증합니다.
3. 배포가 검증되면 JustBot이 스쿼드 놀이터 자료실의 기존 Sound Divider 스레드에 버전별 메시지 한 건을 추가합니다. v0.3.2부터 공지에 사용 방법과 실제 프로그램 화면을 함께 게시합니다. UI가 바뀌면 배포 전에 `docs/mixer.png`도 갱신합니다. 기존 v0.3.0은 SBOM만 소급 게시합니다. 로컬 빌드 및 별도 `-Store`로 실행하는 테스트는 공지를 보내지 않습니다.

공지 실패 시 콘솔에 이유와 재시도 명령이 표시됩니다. `.\distribution\publish.ps1 -RetryNotice <버전>`은 기록된 정식 배포 노트만 사용합니다. 배포 이력·오류·Discord 메시지 ID는 서버에서 제공하지 않는 `updates/release-notices.sqlite3`에 보관합니다. `node distribution/discord-notice.cjs --check`는 지정한 게시글과 봇 권한을 읽기 전용으로 확인합니다.
