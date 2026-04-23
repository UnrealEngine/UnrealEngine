# Updating MetalShaderConverter

When updating MetalShaderConverter, the following locations must also be updated:

- **Dylibs/DLLs**: `Engine/Binaries/ThirdParty/Apple/MetalShaderConverter/`
- **HLSL shader includes**: `Engine/Platforms/Apple/Shaders/ThirdParty/MetalShaderConverter/include/metal_irconverter_ext/`

The HLSL includes live under `Engine/Platforms/` (not `Engine/Source/`) so that cooking for Apple platforms works without syncing the source folder.
