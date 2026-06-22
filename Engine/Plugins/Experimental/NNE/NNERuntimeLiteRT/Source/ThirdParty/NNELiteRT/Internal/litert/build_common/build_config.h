// Configured from build_config.h.in for the UE-vendored NNELiteRT build.
// Both GPU and NPU paths stay enabled at compile time; CPU-only is selected
// at runtime via HwAccelerators on the CompiledModel, not by these defines.

#ifndef LITERT_BUILD_COMMON_BUILD_CONFIG_H_
#define LITERT_BUILD_COMMON_BUILD_CONFIG_H_

#define LITERT_BUILD_CONFIG_DISABLE_GPU 0
#define LITERT_BUILD_CONFIG_DISABLE_NPU 0

#if LITERT_BUILD_CONFIG_DISABLE_GPU
#define LITERT_DISABLE_GPU
#endif  // LITERT_BUILD_CONFIG_DISABLE_GPU

#if LITERT_BUILD_CONFIG_DISABLE_NPU
#define LITERT_DISABLE_NPU
#endif  // LITERT_BUILD_CONFIG_DISABLE_NPU

#endif  // LITERT_BUILD_COMMON_BUILD_CONFIG_H_
