# Sound Divider

Windows에서 게임과 디스코드 소리를 이어폰 하나로 듣는 2채널 믹서입니다. 게임 전용 10밴드 EQ, 채널별 볼륨, 게임·채팅 밸런스를 실시간으로 조절합니다.

![Sound Divider에서 발소리 프리셋을 선택한 화면](docs/mixer.png)

## 실행

1. [최신 릴리스](https://github.com/sanghun0729/sounddivider/releases/latest)에서 **SoundDivider.exe**를 받습니다. Windows x64용 단일 실행 파일입니다.
2. Windows에서 선택할 수 있는 가상 재생 장치 두 개가 필요합니다. 예를 들어 Voicemeeter 드라이버를 사용한다면 게임 출력을 **Voicemeeter Input**, 디스코드의 음성 및 비디오 출력 장치를 **Voicemeeter AUX Input**으로 설정합니다.
3. Sound Divider에서도 같은 두 장치를 선택합니다. **들을 이어폰**에는 실제 이어폰 출력을 지정하고 **믹싱 시작**을 누릅니다. 이어폰을 새로 연결했으면 **새로 고침**을 누릅니다.

가상 장치의 소리는 Sound Divider가 직접 이어폰으로 보냅니다. Voicemeeter 등 다른 믹서에서 같은 소리를 이어폰으로 보내고 있다면 그 경로를 끄면 이중 재생을 피할 수 있습니다.

## 조절

- **게임 EQ**는 32 Hz부터 16 kHz까지 대역별로 ±12 dB 조절할 수 있습니다. 플랫, 저음 강조, 발소리 중 하나를 고르거나 각 슬라이더를 직접 움직이세요. EQ 버튼으로 조정 전후를 비교할 수 있습니다. 프리셋은 이 프로젝트에서 정한 값입니다.
- **게임·채팅 볼륨**은 각각 0–100%입니다. 밸런스 중앙에서는 두 볼륨을 그대로 사용합니다. 게임 쪽으로 옮기면 채팅이, 채팅 쪽으로 옮기면 게임이 서서히 줄어듭니다. 양 끝에서는 한쪽 채널만 들립니다.
- 장치 선택은 믹싱 시작 시 저장합니다. EQ와 볼륨은 창을 닫을 때 저장합니다. 이전 Buds Mixer 설정도 같은 위치인 `%LOCALAPPDATA%\BudsMixer\settings.ini`에서 읽습니다.

## 빌드와 검증

Windows에서 Visual Studio C++ Build Tools와 Windows SDK를 설치한 후 `build.cmd`를 실행합니다. 실행 파일은 `build\SoundDivider.exe`에 생성됩니다.

`build.cmd test`는 EQ의 대역별 이득, 스테레오 분리, 바이패스와 실제 Windows 루프백을 검증합니다. 루프백 테스트는 Voicemeeter Input, AUX Input, VAIO3 Input 세 가상 재생 장치에 테스트음을 사용합니다. 테스트 실행 파일에서 DSP 검사만 수행하려면 `build\verify.exe --dsp`를 실행하세요.
