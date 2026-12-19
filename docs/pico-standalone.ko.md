# PICO 헤드셋에서 쓰는 Venture (비공식 포크)

이 브랜치(`pico-standalone`)는 [Venture](https://github.com/Villagers654/Venture) 0.3.0-rc.7 을 바탕으로 한 비공식 포크다. Venture 프로젝트가 만들거나 지원하는 것이 아니다. 이 포크의 문제를 원본 프로젝트에 보고하지 않는다.

원본 Venture 는 Meta Quest 게임을 PC 에서 돌려 PC VR 헤드셋에 보여 준다. 이 브랜치는 방법을 하나 더한다. Venture 안드로이드 앱이 헤드셋 안에서 게임을 직접 돌린다. PC 도 스트리밍도 필요 없다.

## 원본과 다른 점

- **게임 APK 를 고치지 않는다.** 앱이 게임을 자기 프로세스에 불러들여 실행한다. 게임을 수정하거나 다시 서명하거나 다시 묶지 않는다.
- **로그인은 앱 안에서 한다.** PICO 브라우저는 결과를 앱에 돌려주지 못해서, Venture 가 Meta 로그인 화면을 직접 띄운다.
- **PICO 보정.** Vulkan 게임의 층 색, 위아래가 뒤집힌 영상, 런타임이 거절하던 프레임, 패스스루, 넓은 시야각으로 나란히 그리는 두 눈, Photon 이 1분 반 뒤 꺼지던 이미지 누수.
- **컨트롤러 없이 하기.** Controls 화면의 "Play without controllers": Off, Hands, Eyes and hands. 손을 아는 게임은 자기 손을 그대로 쓴다.
- **게임패드를 Touch 컨트롤러로.** 연결한 게임패드(Xbox 패드, Joy-Con 한 쌍)가 두 컨트롤러 노릇을 하고, 보는 곳을 가리킨다. 버튼 배치는 Controls 화면의 "Eyes and gamepad" 에 있다.
- **PC 에서도.** 같은 게임패드 방식(Controls 의 "A gamepad plays as")과 나란한 눈 옵션(Settings 의 "Eyes")이 이 브랜치의 PC 판에도 있다. 이 포크는 PC 실행 파일을 배포하지 않는다. 소스에서 빌드한다.

## 시험한 것

PICO Space Pro (PICO OS 6.3.1) 에서 한 사람이 시험했다.

| 게임 | 결과 |
|---|---|
| Photon | 영상이 재생된다. 게임패드나 Joy-Con 으로 조작한다. |
| Angry Birds VR | 손으로 플레이할 수 있다. |
| Theater Elsewhere | 화면이 나온다. 게임패드로 조작한다. |

다른 게임과 다른 헤드셋은 시험하지 않았다.

## 알려진 문제

- 눈·손 조작은 쓰기 어렵다. 지금은 게임패드가 편하다.
- 게임을 두 번째로 다시 열 때 가끔 죽는다.
- Widevine DRM 이 필요한 앱은 영상이 나오지 않는다. 이 포크는 DRM 을 우회하지 않는다.
- 64비트 ARM 만 지원한다.

## 설치

1. 헤드셋에서 개발자 모드와 USB 디버깅을 켠다.
2. 다른 Venture APK(원본 것, 또는 다른 키로 서명한 것)가 깔려 있으면 먼저 지운다. 그 로그인과 설정은 사라진다.
3. `adb install -r Venture-PICO-<버전>-arm64.apk`
4. 헤드셋에서 Venture 를 열고, 자기 Meta 계정으로 로그인한 뒤, 자기가 산 게임을 받는다.

배포한 APK 는 개발용 키로 서명했다. 스토어용 키가 아니다.

## 빌드

안드로이드 APK 는 CMake 프리셋 `windows-android-arm64`(또는 `linux-android-arm64`)로 만든다. 구성한 뒤 빌드하면 빌드 폴더의 `apk` 디렉터리에 APK 가 생긴다. `-DVENTURE_ANDROID_DEBUGGABLE=ON` 을 주면 adb 가 붙을 수 있는 개발용 APK 가 된다. 릴리스에서는 끈다.

## 이 포크의 규칙

자기 계정으로 자기가 산 게임만. DRM 우회와 다른 회사 앱의 수정본은 다루지 않는다.
