# HCNetSDK placement

The Hikvision SDK is not redistributed by this project. Download the matching
Linux64 or ArmLinux64 package from the official Hikvision Open Platform, accept
its license, extract it, and pass that directory to `scripts/install.sh`.

For a developer build, this directory may also contain the extracted SDK. The
finder accepts common layouts as long as it can find:

- `HCNetSDK.h`
- `libhcnetsdk.so`
- the accompanying `HCNetSDKCom` directory and vendor dependencies

Do not commit vendor binaries or credentials to source control.
