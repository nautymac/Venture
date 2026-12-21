# The venture-pc branch

This fork keeps two branches:

- **venture-pc** (this one): upstream Venture 0.3.0 for a PC with SteamVR, plus one fix of this fork:
  Photon's video plays (Android Surface canvases, AHardwareBuffer formats, GLES window frames, and
  `eglInitialize`/`eglTerminate` counted per display).
- **venture-psp**: the build that runs Quest apps on a PICO Space Pro headset without a PC.

Each push to venture-pc builds Windows with upstream's own workflow (unsigned) and attaches
`Venture-windows64.zip` and `Venture-windows64-setup.exe` to a pre-release `v0.3.0-pc.N`.
Nothing here is sent upstream. Upstream: [Villagers654/Venture](https://github.com/Villagers654/Venture) (GPL-3.0).

---

이 포크에는 브랜치가 둘 있습니다.

- **venture-pc** (이 브랜치): 원본 Venture 0.3.0을 SteamVR이 있는 PC에서 쓰는 판에, 이 포크의 Photon 영상 재생 수정 하나를 더했습니다.
- **venture-psp**: PC 없이 PICO Space Pro 헤드셋에서 Quest 앱을 돌리는 판입니다.

venture-pc에 올릴 때마다 원본의 Windows 빌드 절차(서명 없음)로 빌드해, `Venture-windows64.zip`과 `Venture-windows64-setup.exe`를 pre-release `v0.3.0-pc.N`에 붙입니다.
