# Shared dependency versions for setup.sh and build.sh.
IPCAM_SDK_URL=https://github.com/bekencorp/bk_avdk_smp.git
IPCAM_SDK_COMMIT=a4a71ea1482d4c42d0e1bfc4f983b30f529b7be4
# Validated linux/amd64 image, pinned so tag updates cannot change the toolchain.
IPCAM_BUILD_IMAGE=bekencorp/armino-idk:1.5@sha256:5c85a6428490220c796a77a2d72bd7371be409b55e0f9a1e844a7b7a8066c1ed
