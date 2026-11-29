# Sound Divider 작업 지침

이 저장소의 원격은 `https://github.com/sanghun0729/sounddivider.git`입니다. 사용자는 이 프로젝트의 변경을 GitHub에서 계속 버전 관리하도록 요청했습니다.

프로젝트의 기준 경로는 `D:\Codex\SoundDivider`입니다. 릴리스는 이 노트북에서 `distribution\publish.ps1`로 배포하고 클라이언트 다운로드를 검증하세요. 개인 서명 키는 Windows CNG 키 저장소에서 관리합니다.

완료한 변경은 관련 빌드와 검증을 거쳐 커밋하고 현재 작업 브랜치의 원격 추적 브랜치에 푸시하세요. 기본 브랜치는 `main`입니다. 다른 작업자의 변경이 먼저 올라왔으면 가져와 통합한 뒤 다시 검증하세요. 정식 배포 시 버전별 한국어 변경 사항을 작성하고 `distribution/publish.ps1`을 사용하세요. 이 명령이 GitHub 태그·릴리스 자산, 노트북 업데이트, 검증, Discord 공지를 연결합니다. 공지만 실패하면 `-RetryNotice <버전>`으로 재시도하세요.
