// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderFormatD3D.h"
#include "ShaderCompilerCommon.h"
#include "Containers/ArrayView.h"
#include "ShaderPreprocessor.h"
#include "ShaderPreprocessTypes.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "DXCWrapper.h"
#include "ShaderBuildFunction.h"

DEFINE_LOG_CATEGORY(LogD3DShaderCompiler);

// Shader formats
static FName NAME_PCD3D_SM6(TEXT("PCD3D_SM6"));
static FName NAME_PCD3D_SM5(TEXT("PCD3D_SM5"));
static FName NAME_PCD3D_ES3_1(TEXT("PCD3D_ES31"));
static FName NAME_PCD3D_ES3_1_DXC(TEXT("PCD3D_ES31_DXC"));

// Preferred shader code formats
static FName NAME_DXIL(TEXT("DXIL"));

static constexpr FGuid UE_SHADER_PCD3D_SHARED_VER("EEEBC45D-4CB8-47DD-932D-3B009CE96D38");
static constexpr FGuid UE_SHADER_PCD3D_SM6_VER("3B837420-DBFE-487D-BE3C-8445A3446168");
static constexpr FGuid UE_SHADER_PCD3D_SM5_VER("6B9EA08F-B268-4220-879F-34ED04093C1C");
static constexpr FGuid UE_SHADER_PCD3D_ES3_1_VER("F7D9C002-2B3B-4F6C-99D7-B869DB811F9F");
static constexpr FGuid UE_SHADER_PCD3D_ES3_1_DXC_VER("06B7F7E7-E6AB-4820-9237-DFDDE8C2E2C9");

/** Version for any code in this module that affects build function input/output in a way that is not covered by GetVersion. */
static constexpr FGuid UE_SHADER_PCD3D_BUILD_VER("0B3C8F2E-6A41-4C77-8D52-3F1E9A7B4D10");

class FShaderFormatD3D : public UE::ShaderCompilerCommon::FBaseShaderFormat
{
	uint32 DxcVersionHash = 0;

public:

	FShaderFormatD3D(uint32 InDxcVersionHash)
		: DxcVersionHash(InDxcVersionHash)
	{
	}

	inline uint32 GetVersionHash(const FGuid& InVersion) const
	{
		const uint32 BaseHash = GetTypeHash(UE_SHADER_PCD3D_SHARED_VER);
		uint32 VersionHash = GetTypeHash(InVersion);

		return HashCombine(BaseHash, VersionHash);
	}

	virtual uint32 GetVersion(FName Format) const override
	{
		if (Format == NAME_PCD3D_SM6)
		{
			uint32 ShaderModelHash = GetVersionHash(UE_SHADER_PCD3D_SM6_VER);

			// Make sure we recompile if EShaderCodeFeatures gets bigger
			ShaderModelHash = HashCombine(ShaderModelHash, GetTypeHash(sizeof(EShaderCodeFeatures)));

			return HashCombine(DxcVersionHash, ShaderModelHash);
		}
		else if (Format == NAME_PCD3D_SM5)
		{
			uint32 ShaderModelHash = GetVersionHash(UE_SHADER_PCD3D_SM6_VER);

			// Make sure we recompile if EShaderCodeFeatures gets bigger
			ShaderModelHash = HashCombine(ShaderModelHash, GetTypeHash(sizeof(EShaderCodeFeatures)));

			// Technically not needed for regular SM5 compiled with legacy compiler,
			// but PCD3D_SM5 currently includes ray tracing shaders that are compiled with new compiler stack.
			return HashCombine(DxcVersionHash, ShaderModelHash);
		}
		else if (Format == NAME_PCD3D_ES3_1) 
		{
			// Shader DXC signature is intentionally not included, as ES3_1 target always uses legacy compiler.
			return GetVersionHash(UE_SHADER_PCD3D_ES3_1_VER);
		}
		else if (Format == NAME_PCD3D_ES3_1_DXC)
		{
			uint32 ShaderModelHash = GetVersionHash(UE_SHADER_PCD3D_ES3_1_DXC_VER);

			// Make sure we recompile if EShaderCodeFeatures gets bigger
			ShaderModelHash = HashCombine(ShaderModelHash, GetTypeHash(sizeof(EShaderCodeFeatures)));

			return HashCombine(DxcVersionHash, ShaderModelHash);
		}
		checkf(0, TEXT("Unknown Format %s"), *Format.ToString());
		return 0;
	}

	virtual bool GetPlatformShaderHash(FName Format, TConstArrayView<uint8> ShaderCode, TArray<uint8>& OutHash) const override
	{
		return UE::ShaderCompilerCommon::GetDXBCShaderHash(ShaderCode, OutHash);
	}

	virtual bool GetShaderSymbolNames(FName Format, TConstArrayView<uint8> PlatformHash, TArray<FString>& OutNames) const override
	{
		// DXC also writes a .dxil file. FXC writes only the .pdb, and compiles most of SM5 (SM5 ray tracing uses DXC).
		return UE::ShaderCompilerCommon::GetDXCShaderSymbolNames(PlatformHash, OutNames, Format == NAME_PCD3D_SM6 || Format == NAME_PCD3D_ES3_1_DXC);
	}

	virtual void GetSupportedFormats(TArray<FName>& OutFormats) const override
	{
		OutFormats.Add(NAME_PCD3D_SM6);
		OutFormats.Add(NAME_PCD3D_SM5);
		OutFormats.Add(NAME_PCD3D_ES3_1);
		OutFormats.Add(NAME_PCD3D_ES3_1_DXC);
	}

	static bool IsValidD3DShaderFormat(FName Format)
	{
		return
		(
			Format == NAME_PCD3D_SM6 ||
			Format == NAME_PCD3D_SM5 ||
			Format == NAME_PCD3D_ES3_1 ||
			Format == NAME_PCD3D_ES3_1_DXC
		);
	}

	static bool IsSM68(const FShaderCompilerInput& Input)
	{
		return IsWorkGraphShaderFrequency(Input.Target.GetFrequency());
	}

	static bool IsSM66(const FShaderCompilerInput& Input)
	{
		return Input.ShaderFormat == NAME_PCD3D_SM6 || IsRayTracingShaderFrequency(Input.Target.GetFrequency());
	}

	// Do we need any SM6.0 features?
	static bool RequiresSM6Features(const FShaderCompilerInput& Input)
	{
		return IsSM68(Input)
			|| IsSM66(Input)
			|| Input.Environment.CompilerFlags.Contains(CFLAG_WaveOperations)
			// TODO: Forcing DXC should not change platform flags, this needs to be moved to IsSM60 once existing uses are accounted for.
			|| Input.Environment.CompilerFlags.Contains(CFLAG_ForceDXC)
			|| Input.PreferredShaderCodeFormat == NAME_DXIL
			;
	}

	// Do we need to compile with SM6.0 at all? We can compile with 6.0 but not require the language features
	static bool IsSM60(const FShaderCompilerInput& Input)
	{
		return RequiresSM6Features(Input)
			|| Input.Environment.GetCompileArgument(TEXT("PLATFORM_MAX_SAMPLERS"), 0) > 16
			|| (Input.ShaderFormat == NAME_PCD3D_ES3_1_DXC);
	}

	static ED3DShaderModel DetermineShaderModel(const FShaderCompilerInput& Input)
	{
		if (IsSM68(Input))
		{
			return ED3DShaderModel::SM6_8;
		}

		if (IsSM66(Input))
		{
			return ED3DShaderModel::SM6_6;
		}

		if (IsSM60(Input))
		{
			return ED3DShaderModel::SM6_0;
		}

		return ED3DShaderModel::SM5_0;
	}

	virtual void CompilePreprocessedShader(
		const FShaderCompilerInput& Input, 
		const FShaderPreprocessOutput& PreprocessOutput, 
		FShaderCompilerOutput& Output) const override
	{
		// Fill in ShaderDiagnosticDatas into the output result before calling CompileD3DShader as it will use and serialize its content
		Output.ShaderDiagnosticDatas = PreprocessOutput.GetDiagnosticDatas();

		CompileD3DShader(Input, PreprocessOutput, Output, DetermineShaderModel(Input));
	}

	static void AddShaderTargetDefines(FShaderCompilerInput& Input, uint32 ShaderTargetMajor, uint32 ShaderTargetMinor)
	{
		// Inserting our own versions of these defines since we preprocess our shader source before we actually use something that defines them.
		Input.Environment.SetDefine(TEXT("__SHADER_TARGET_MAJOR"), ShaderTargetMajor);
		Input.Environment.SetDefine(TEXT("__SHADER_TARGET_MINOR"), ShaderTargetMinor);
	}

	void ModifyShaderCompilerInput(FShaderCompilerInput& Input) const final
	{
		checkf(IsValidD3DShaderFormat(Input.ShaderFormat), TEXT("Unknown D3D shader format %s"), *Input.ShaderFormat.ToString());
		const ED3DShaderModel ShaderModel = DetermineShaderModel(Input);

		// Our compilers only support HLSL
		Input.Environment.SetDefine(TEXT("COMPILER_HLSL"), true);

		// Assume min. spec HW supports with DX12/SM5
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_ROV"), true);

		const bool bSM6Features = RequiresSM6Features(Input);
		const bool bDXC         = DoesShaderModelRequireDXC(ShaderModel);

		// Compiler specific defines
		Input.Environment.SetDefine(TEXT("COMPILER_FXC"), !bDXC);
		Input.Environment.SetDefine(TEXT("COMPILER_DXC"),  bDXC);

		// Do we need SM6.0+ features enabled? This is intentionally disconnected from the ED3DShaderModel to allow SM6.0 to be used without new language features.
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_CONSTANTBUFFER_OBJECT"), bSM6Features);
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_SM6_0_WAVE_OPERATIONS"), bSM6Features);
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_DIAGNOSTIC_BUFFER"),     bSM6Features);

		const bool bSM6Profile = ShaderModel >= ED3DShaderModel::SM6_6;
		const bool bSM5Profile = Input.ShaderFormat == NAME_PCD3D_SM5;
		const bool bES3_1Profile = Input.ShaderFormat == NAME_PCD3D_ES3_1 || Input.ShaderFormat == NAME_PCD3D_ES3_1_DXC;

		// "profiles" are almost analogous to ERHIFeatureLevel but RT shaders are forcing themselves to SM6
		Input.Environment.SetDefine(TEXT("SM6_PROFILE"), bSM6Profile);
		Input.Environment.SetDefine(TEXT("SM5_PROFILE"), bSM5Profile);
		Input.Environment.SetDefine(TEXT("ES3_1_PROFILE"), bES3_1Profile);

		if (!bSM6Profile && !bSM5Profile)
		{
			Input.Environment.SetDefine(TEXT("COMPILER_SUPPORTS_ATTRIBUTES"), true);
			Input.Environment.SetDefine(TEXT("PLATFORM_PREFER_SRGB_BRANCH"), true);
		}

		// Add SM6.6+ specific defines. None of these are intended to be enabled in lower SM's
		if (ShaderModel >= ED3DShaderModel::SM6_6)
		{
			Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_REAL_TYPES"),         Input.Environment.CompilerFlags.Contains(CFLAG_AllowRealTypes));
			Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_INLINE_RAY_TRACING"), Input.Environment.CompilerFlags.Contains(CFLAG_InlineRayTracing));

			Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_STATIC_SAMPLERS"),  true);
			Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_CALLABLE_SHADERS"), true);
			Input.Environment.SetDefine(TEXT("COMPILER_SUPPORTS_NOINLINE"),         true);
		}

		// Add defines for our specific shader model (5.0, 6.0, 6.6)
		switch (ShaderModel)
		{
		case ED3DShaderModel::SM5_0:
			AddShaderTargetDefines(Input, 5, 0);
			break;
		case ED3DShaderModel::SM6_0:
			AddShaderTargetDefines(Input, 6, 0);
			break;
		case ED3DShaderModel::SM6_6:
			AddShaderTargetDefines(Input, 6, 6);
			break;
		case ED3DShaderModel::SM6_8:
			AddShaderTargetDefines(Input, 6, 8);
			break;
		}

		// For mobile emulation
		if (Input.Environment.CompilerFlags.Contains(CFLAG_ForceFullFloatPrecision))
		{
			Input.Environment.SetDefine(TEXT("FORCE_FLOATS"), (uint32)1);
		}

		// Enable relaxed precision define when targeting a mobile preview platform, so "half" types alias to "min16float" instead of "float".
		if (bES3_1Profile
			&& (Input.Environment.CompilerFlags.Contains(CFLAG_UseHalfFloatPrecision)
				|| (Input.SharedEnvironment.IsValid() && Input.SharedEnvironment->CompilerFlags.Contains(CFLAG_UseHalfFloatPrecision))))
		{
			Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_RELAXED_PRECISION"), 1);
		}
	}

	virtual const TCHAR* GetPlatformIncludeDirectory() const override
	{
		return TEXT("D3D");
	}
};


/**
 * Module for D3D shaders
 */

static IShaderFormat* Singleton = nullptr;

class FShaderFormatD3DModule : public IShaderFormatModule, public FDxcModuleWrapper
{
public:
	virtual ~FShaderFormatD3DModule()
	{
		BuildFunctions.Unregister();
		delete Singleton;
		Singleton = nullptr;
	}

	virtual void StartupModule() override
	{
		BuildFunctions.Register(GetShaderFormat(), UE_SHADER_PCD3D_BUILD_VER);
	}

	virtual IShaderFormat* GetShaderFormat() override
	{
		if (!Singleton)
		{
			Singleton = new FShaderFormatD3D(FDxcModuleWrapper::GetModuleVersionHash());
		}
		return Singleton;
	}

private:
	// ShaderConductor is delay-loaded by name from outside the executable directory.
	// It must be loaded by path before the DXC and FXC fallback paths call into it.
	// A member keeps it out of the version.
	FShaderConductorModuleWrapper ShaderConductorModule;
	UE::ShaderBuild::FShaderBuildFunctions BuildFunctions;
};

IMPLEMENT_MODULE( FShaderFormatD3DModule, ShaderFormatD3D);
