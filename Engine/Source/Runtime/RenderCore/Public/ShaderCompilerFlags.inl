// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ShaderCompilerFlags.inl: Flags used in ECompilerFlags enumeration.
=============================================================================*/

#ifndef SHADER_COMPILER_FLAGS_ENTRY
#error SHADER_COMPILER_FLAGS_ENTRY must be defined before including ShaderCompilerFlags.inl
#endif

SHADER_COMPILER_FLAGS_ENTRY( CFLAG_PreferFlowControl )
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_Debug )
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_AvoidFlowControl )
// Disable shader validation
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_SkipValidation )
// Only allows standard optimizations, not the longest compile times.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_StandardOptimization )
// Always optimize even when CFLAG_Debug is set. Required for some complex shaders and features.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ForceOptimization )
// Shader should generate symbols for debugging.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_GenerateSymbols )
// Shader should insert debug/name info at the risk of generating non-deterministic libraries
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ExtraShaderData )
// Allows the (external) symbols to be specific to each shader rather than trying to deduplicate.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_AllowUniqueSymbols )
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_NoFastMath )
// Explicitly enforce zero initialization on shader platforms that may omit it.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ZeroInitialise )
// Explicitly enforce bounds checking on shader platforms that may omit it.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_BoundsChecking )
// Force removing unused interpolators for platforms that can opt out
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ForceRemoveUnusedInterpolators )
// Hint that it is a vertex to geometry shader
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_VertexToGeometryShader )
// Hint that it is a vertex to primitive shader
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_VertexToPrimitiveShader )
// Hint that a vertex shader should use automatic culling on certain platforms.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_VertexUseAutoCulling )
// Prepare the shader for archiving in the native binary shader cache format
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_Archive )
// Shaders uses external texture so may need special runtime handling
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_UsesExternalTexture )
// Use emulated uniform buffers on supported platforms
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_UseEmulatedUB )
// Enable wave operation intrinsics (requires DX12 and DXC/DXIL on PC).
// Check GRHISupportsWaveOperations before using shaders compiled with this flag at runtime.
// https://github.com/Microsoft/DirectXShaderCompiler/wiki/Wave-Intrinsics
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_WaveOperations )
// Use DirectX Shader Compiler (DXC) to compile all shaders ) intended for compatibility testing.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ForceDXC )
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_SkipOptimizations )
// Temporarily disable optimizations with DXC compiler only ) intended to workaround shader compiler bugs until they can be resolved with 1st party
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_SkipOptimizationsDXC )
// Typed UAV loads are disallowed by default ) as Windows 7 D3D 11.0 does not support them; this flag allows a shader to use them.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_AllowTypedUAVLoads )
// Prefer shader execution in wave32 mode if possible.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_Wave32 )
// Enable support of inline raytracing in compute shader.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_InlineRayTracing )
// Enable support of C-style data types for platforms that can. Check for PLATFORM_SUPPORTS_REAL_TYPES and FDataDrivenShaderPlatformInfo::GetSupportsRealTypes()
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_AllowRealTypes )
// Precompile HLSL to optimized HLSL ) then forward to FXC. Speeds up some shaders that take longer with FXC and works around crashes in FXC.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_PrecompileWithDXC )
// Enable HLSL 2021 version. Enables templates ) operator overloaing ) C++ style function overloading. Contains breaking change with short-circuiting evaluation.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_HLSL2021 )
// Allow warnings to be treated as errors
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_WarningsAsErrors )
// Enabled if bindless resources are enabled for the platform
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_BindlessResources )
// Enabled if bindless samplers are enabled for the platform
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_BindlessSamplers )
// Force disable bindless resources and samplers on a shader
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ForceBindful )
// EXPERIMENTAL: Run the shader re-writer that removes any unused functions/resources/types from source code before compilation.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_RemoveDeadCode )
// Enable CullBeforeFetch optimization on supported platforms
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_CullBeforeFetch )
// Enable WarpCulling optimization on supported platforms
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_WarpCulling )
// Shader should generate minimal symbols info
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_GenerateSymbolsInfo )
// Enabled root constants optimization on supported platforms
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_RootConstants )
// Specifies that a shader provides derivatives ) and the compiler should look in the compiled ISA for any instructions requiring
// auto derivatives. If none are found ) the shader will be marked with EShaderResourceUsageFlags::NoDerivativeOps ) meaning that
// calling code can safely assume only provided derivatives are used.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_CheckForDerivativeOps )
// Shader is used with indirect draws. This flag is currently used to fix a platform specific problem with certain (rare) indirect draw setups ) but it is intended to be set for all indirect draw shaders in the future.
// Must not be used on shaders that are used with direct draws. Doing so might cause crashes or visual corruption on certain platforms.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_IndirectDraw )
// Shader is used with shader bundles.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ShaderBundle )
// Shader code should not be stripped of comments/whitespace/line directives at the end of preprocessing
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_DisableSourceStripping )
// Shader uses RHI Shader Binding Layout for global shader binding
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_ShaderBindingLayout )
// Request full shader analysis artifacts in output statistics. This may contain multiple compilation steps in full text form.
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_OutputAnalysisArtifacts )
SHADER_COMPILER_FLAGS_ENTRY( CFLAG_Max )


