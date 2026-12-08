// Copyright Epic Games, Inc. All Rights Reserved.


#include "RHIShaderFormatDefinitions.inl"
#include "ShaderCompilerCommon.h"
#include "ShaderCompilerDefinitions.h"
#include "ShaderParameterParser.h"
#include "ShaderPreprocessTypes.h"
#include "SpirvReflectCommon.h"
#include "Misc/FileHelper.h"

#include "WebGPUShaderFormat.h"
#include "WebGPUShaderResources.h"

#include "SpirVShaderCompiler.inl"


static FName WEBGPU_MOBILE("SF_WEBGPU_MOBILE");

class FWebGPUShaderCompilerInternalState : public FSpirvShaderCompilerInternalState
{
public:
	
	FWebGPUShaderCompilerInternalState(const FShaderCompilerInput& Input, const FShaderParameterParser* InParameterParser)
		: FSpirvShaderCompilerInternalState(Input, InParameterParser)
		, ShaderFormat(Input.ShaderFormat)
//		, CompilerFlags(Input.Environment.CompilerFlags)
//		, bIsRayTracing(Input.IsRayTracingShader())
	{
		checkf(ShaderFormat == WEBGPU_MOBILE, TEXT("Using unknown shaderformat %s with WebGPUShaderCompiler"), *ShaderFormat.ToString());
	}
	
	bool IsSM6() const override final
	{
		return false;
	}

	bool IsSM5() const override final
	{
		return false;
	}

	bool IsMobileES31() const override final
	{
		return ShaderFormat == WEBGPU_MOBILE;
	}

	CrossCompiler::FShaderConductorOptions::ETargetEnvironment GetMinimumTargetEnvironment() const override final
	{
		return CrossCompiler::FShaderConductorOptions::ETargetEnvironment::Vulkan_1_1;
	}

	bool IsAndroid() const override final
	{
		return false;
	}

	bool SupportsOfflineCompiler() const override final
	{
		return false;
	}
private:
	FName ShaderFormat;
};



struct FVulkanShaderParameterParserPlatformConfiguration : public FShaderParameterParser::FPlatformConfiguration
{
	FVulkanShaderParameterParserPlatformConfiguration(const FShaderCompilerInput& Input, TMap<FStringView, FStringView>& InReplacedGlobals)
		: FShaderParameterParser::FPlatformConfiguration()
		, bIsRayTracingShader(Input.IsRayTracingShader())
		, HitGroupSystemIndexBufferName(FShaderParameterParser::kBindlessSRVPrefix + FString(TEXT("HitGroupSystemIndexBuffer")))
		, HitGroupSystemVertexBufferName(FShaderParameterParser::kBindlessSRVPrefix + FString(TEXT("HitGroupSystemVertexBuffer")))
		, ReplacedGlobals(InReplacedGlobals)
	{
		EnumAddFlags(Flags, EShaderParameterParserConfigurationFlags::SupportsBindless | EShaderParameterParserConfigurationFlags::BindlessUsesArrays);

		// Create a _RootShaderParameters and bind it in slot 0 like any other uniform buffer
		if (Input.Target.GetFrequency() == SF_RayGen && Input.RootParametersStructure != nullptr)
		{
			StableConstantBufferType = TEXTVIEW("cbuffer");
			EnumAddFlags(Flags, EShaderParameterParserConfigurationFlags::UseStableConstantBuffer);
		}

		// Place loose data params in the shader record for shaders with bindless UBs
		if (bIsRayTracingShader && (Input.Target.GetFrequency() != SF_RayGen))
		{
			EnumAddFlags(Flags, EShaderParameterParserConfigurationFlags::ReplaceGlobals);
		}
	}

	virtual FString GenerateBindlessAccess(EBindlessConversionType BindlessType, FStringView FullTypeString, FStringView ArrayNameOverride, FStringView IndexString) const final
	{
		if (bIsRayTracingShader && (BindlessType == EBindlessConversionType::SRV))
		{
			// Patch the HitGroupSystemIndexBuffer/HitGroupSystemVertexBuffer indices to use the ones contained in the shader record
			if (IndexString == HitGroupSystemIndexBufferName)
			{
				IndexString = TEXTVIEW("VulkanHitGroupSystemParameters.BindlessHitGroupSystemIndexBuffer");
			}
			else if (IndexString == HitGroupSystemVertexBufferName)
			{
				IndexString = TEXTVIEW("VulkanHitGroupSystemParameters.BindlessHitGroupSystemVertexBuffer");
			}
		}

		// Heap[Index]
		return FString::Printf(TEXT("%.*s[%.*s]"),
			ArrayNameOverride.Len(), ArrayNameOverride.GetData(),
			IndexString.Len(), IndexString.GetData());
	}

	// Fill the global with the value stored in the shader record
	virtual FString ReplaceGlobal(FStringView FullDeclString, FStringView ParamName) const final
	{
		ReplacedGlobals.Add(ParamName, FullDeclString);

		FString NewDecl(FullDeclString);
		NewDecl = TEXT("static ") + NewDecl;
		NewDecl.InsertAt(NewDecl.Find(TEXT(";")), FString::Printf(TEXT(" = VulkanHitGroupSystemParameters.Globals.%.*s"), ParamName.Len(), ParamName.GetData()));
		return NewDecl;
	}

	const bool bIsRayTracingShader;
	const FString HitGroupSystemIndexBufferName;
	const FString HitGroupSystemVertexBufferName;
	TMap<FStringView, FStringView>& ReplacedGlobals;
};

void CompileWebGPUShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& InPreprocessOutput, FShaderCompilerOutput& Output)
{
	FString EntryPointName = Input.EntryPointName;
	FString PreprocessedSource(InPreprocessOutput.GetSourceViewWide());

	TMap<FStringView, FStringView> ReplacedGlobals; // Note: these FStringView point to memory in FShaderParameterParser
	FVulkanShaderParameterParserPlatformConfiguration PlatformConfiguration(Input, ReplacedGlobals);
	FShaderParameterParser ShaderParameterParser(PlatformConfiguration);
	if (!ShaderParameterParser.ParseAndModify(Input, Output.Errors, PreprocessedSource))
	{
		// The FShaderParameterParser will add any relevant errors.
		return;
	}

	
	FWebGPUShaderCompilerInternalState InternalState(Input, &ShaderParameterParser);

	if (InternalState.bUseBindlessUniformBuffer)
	{
		InternalState.AllBindlessUBs = SpirvShaderCompiler::ConvertUBToBindless(PreprocessedSource);
	}

	if (ShaderParameterParser.DidModifyShader() || InternalState.AllBindlessUBs.Num() > 0)
	{
		UE::ShaderCompilerCommon::ApplyFinalShaderSource(Output, Input, PreprocessedSource);
	}

	bool bSuccess = false;

	// Convert to ANSI prior to calling into ShaderConductor. This copy would have been incurred
	// by SC itself anyways, but would (will?) also be unnecessary if (when) shader parameter parser
	// is modified to operate on ANSI strings.
	const FShaderSource::FStringType PreprocessedSourceToCompile(PreprocessedSource);

#if PLATFORM_MAC || PLATFORM_WINDOWS || PLATFORM_LINUX
	// HitGroup shaders might have multiple entrypoints that we combine into a single blob
	if (InternalState.HasMultipleEntryPoints())
	{
		bSuccess = SpirvShaderCompiler::CompileShaderGroup(InternalState, PreprocessedSourceToCompile, Output);
	}
	else
	{
		// Compile regular shader via ShaderConductor (DXC)
		SpirvShaderCompilerSerializedOutput SerializedOutput;
		bSuccess = SpirvShaderCompiler::CompileWithShaderConductor(InternalState, PreprocessedSourceToCompile, SerializedOutput, Output);

		if (InternalState.bUseBindlessUniformBuffer)
		{
			SpirvShaderCompiler::UpdateBindlessUBs(InternalState, SerializedOutput, Output);
		}

		// Write out the header and shader source code (except for the extra shaders in hit groups)
		checkf(!(bSuccess && SerializedOutput.Spirv.Data.Num() == 0), TEXT("shader compilation was reported as successful but SPIR-V module is empty"));
		FMemoryWriter Ar(Output.ShaderCode.GetWriteAccess(), true);
		Ar << SerializedOutput.Header;
		Ar << SerializedOutput.ShaderResourceTable;

		// validate no two bindings are the same
		int UsedBindings[32] = { 0 };
		FMemory::Memset(UsedBindings, 0xFF);
		bool bSRTFailed = false;
		for (int SRTIndex : SerializedOutput.ShaderResourceTable.GetTextureMap())
		{
			if (SRTIndex < 0) continue;
			int Binding = FRHIResourceTableEntry::GetBindIndex(SRTIndex);
			if (UsedBindings[Binding] != SRTIndex && UsedBindings[Binding] >= 0) bSRTFailed = true;
			UsedBindings[Binding] = SRTIndex;
		}
		for (int SRTIndex : SerializedOutput.ShaderResourceTable.GetShaderResourceViewMap())
		{
			if (SRTIndex < 0) continue;
			int Binding = FRHIResourceTableEntry::GetBindIndex(SRTIndex);
			if (UsedBindings[Binding] != SRTIndex && UsedBindings[Binding] >= 0) bSRTFailed = true;
			UsedBindings[Binding] = SRTIndex;
		}
		for (int SRTIndex : SerializedOutput.ShaderResourceTable.GetUnorderedAccessViewMap())
		{
			if (SRTIndex < 0) continue;
			int Binding = FRHIResourceTableEntry::GetBindIndex(SRTIndex);
			if (UsedBindings[Binding] != SRTIndex && UsedBindings[Binding] >= 0) bSRTFailed = true;
			UsedBindings[Binding] = SRTIndex;
		}


		TArray<uint8> WGSLSource;
		if (bSuccess)
		{
			FString BasePath = FPaths::Combine(*FPaths::EngineDir(), TEXT("Intermediate"), *FString::Printf(TEXT("webgpu_%d_%d"), FPlatformTLS::GetCurrentThreadId(), FPlatformProcess::GetCurrentProcessId()));
			FString OutSpv = BasePath + TEXT(".spv");
			FString OutWgsl = BasePath + TEXT(".wgsl");

			FString Tint = FPaths::Combine(*FPaths::EngineDir(), TEXT("Platforms/Wasm/Binaries/ThirdParty/Tint"), ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()), TEXT("tint"));
#if PLATFORM_WINDOWS
			Tint += TEXT(".exe");
#endif

			const size_t SpirvDataSize = SerializedOutput.Spirv.Data.Num() * 4;
			{
				TUniquePtr<FArchive> SpirvAr = TUniquePtr<FArchive>(IFileManager::Get().CreateFileWriter(*OutSpv));
				if (!SpirvAr)
				{
					return;
				}
				SpirvAr->Serialize(SerializedOutput.Spirv.Data.GetData(), SpirvDataSize);
			}

			int32 ReturnCode;
			FString StdOut, StdErr;
			FPlatformProcess::ExecProcess(*Tint, *FString::Printf(TEXT("%s -o %s"), *OutSpv, *OutWgsl), &ReturnCode, &StdOut, &StdErr, nullptr);
			if (ReturnCode != 0)
			{
				Output.bSucceeded = false;
				FShaderCompilerError& NewError = Output.Errors.AddDefaulted_GetRef();
				NewError.StrippedErrorMessage = FString::Printf(
					TEXT("Tint error: %s"),
					*StdErr);
			}
			else
			{
				FFileHelper::LoadFileToArray(WGSLSource, *OutWgsl);
				WGSLSource.AddZeroed(1);
				if (InternalState.GetShaderFrequency() == SF_Pixel)
				{
					// pixel shaders need to use bindgroup 1 so that the binding indices don't stomp on each other
					// Replace "@group(0)" -> "@group(1)"
					char* CodeString = (char*)WGSLSource.GetData();
					const char* SearchString = "@group(0)";
					int32 SearchStringLen = FCStringAnsi::Strlen(SearchString);
					while (CodeString)
					{
						CodeString = FCStringAnsi::Strstr(CodeString, SearchString);
						if (CodeString)
						{
							CodeString[7 /* offset to '0'*/] = '1';
							CodeString += SearchStringLen;
						}
					}
				}



				#if (0)//bSRTFailed)
				{
					FString CodeCode((char*)WGSLSource.GetData());

					Output.bSucceeded = false;
					FShaderCompilerError& NewError = Output.Errors.AddDefaulted_GetRef();
					NewError.StrippedErrorMessage = TEXT("Multiple SRT entries");

					static int Index = 0;
					FString SRTHlslOut = FString::Printf(TEXT("D:\\srt_%d.hlsl"), Index);
					FString SRTWgslOut = FString::Printf(TEXT("D:\\srt_%d.wgsl"), Index);
					FString SRTOut = FString::Printf(TEXT("D:\\srt_%d.txt"), Index);
					FFileHelper::SaveStringToFile(PreprocessedSource, *SRTHlslOut, FFileHelper::EEncodingOptions::ForceUTF8);
					FFileHelper::SaveStringToFile(CodeCode, *SRTWgslOut, FFileHelper::EEncodingOptions::ForceUTF8);


					TStringBuilder<0> SRTText;
					SRTText.Append(TEXT("SRT:\n"));
					SRTText.Appendf(TEXT("  %d Textures:\n"), SerializedOutput.ShaderResourceTable.GetTextureMap().Num());
					for (int SRTIndex : SerializedOutput.ShaderResourceTable.GetTextureMap())
					{
						SRTText.Appendf(TEXT("    binding: %d, resource index: %d, buffer index: %d\n"), FRHIResourceTableEntry::GetBindIndex(SRTIndex), FRHIResourceTableEntry::GetResourceIndex(SRTIndex), FRHIResourceTableEntry::GetUniformBufferIndex(SRTIndex));
					}
					SRTText.Appendf(TEXT("  %d SRVs:\n"), SerializedOutput.ShaderResourceTable.GetShaderResourceViewMap().Num());
					for (int SRTIndex : SerializedOutput.ShaderResourceTable.GetShaderResourceViewMap())
					{
						SRTText.Appendf(TEXT("    binding: %d, resource index: %d, buffer index: %d\n"), FRHIResourceTableEntry::GetBindIndex(SRTIndex), FRHIResourceTableEntry::GetResourceIndex(SRTIndex), FRHIResourceTableEntry::GetUniformBufferIndex(SRTIndex));
					}
					SRTText.Appendf(TEXT("  %d UAVs:\n"), SerializedOutput.ShaderResourceTable.GetUnorderedAccessViewMap().Num());
					for (int SRTIndex : SerializedOutput.ShaderResourceTable.GetUnorderedAccessViewMap())
					{
						SRTText.Appendf(TEXT("    binding: %d, resource index: %d, buffer index: %d\n"), FRHIResourceTableEntry::GetBindIndex(SRTIndex), FRHIResourceTableEntry::GetResourceIndex(SRTIndex), FRHIResourceTableEntry::GetUniformBufferIndex(SRTIndex));
					}
					FFileHelper::SaveStringToFile(SRTText.ToString(), *SRTOut, FFileHelper::EEncodingOptions::ForceUTF8);

					FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Failed SRT %s, %d\n"), *Input.GetSourceFilename(), Index++);
				}
				#endif


				//FString CodeCode((char*)WGSLSource.GetData());
				//if (CodeCode.Contains(TEXT("GPUSkinVFBase_Common_BoneMatrices")))
				//{
				//	FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Source code: %s\n"), *CodeCode);
				//}
			}
			IPlatformFile::GetPlatformPhysical().DeleteFile(*OutSpv);
			IPlatformFile::GetPlatformPhysical().DeleteFile(*OutWgsl);
		}

		uint32 WgslCodeSizeBytes = WGSLSource.Num();
		Ar << WgslCodeSizeBytes;
		if (WGSLSource.Num() > 0)
		{
			Ar.Serialize((uint8*)WGSLSource.GetData(), WgslCodeSizeBytes);
		}

		Ar << PreprocessedSource;
	}
#endif // PLATFORM_MAC || PLATFORM_WINDOWS || PLATFORM_LINUX
	
	if (InternalState.bUseBindlessUniformBuffer)
	{
		// HACK: Because of heavy code alterations with bindless ray tracing shaders, line numbers will be all over the place.  Remove the tag that leads to remapping...
		for (FShaderCompilerError& ErrorMsg : Output.Errors)
		{
			ErrorMsg.StrippedErrorMessage.ReplaceInline(TEXT("__UE_FILENAME_SENTINEL"), *Input.GenerateShaderName());
		}
	}

	if (Input.Environment.CompilerFlags.Contains(CFLAG_ExtraShaderData))
	{
		Output.ShaderCode.AddOptionalData(FShaderCodeName::Key, TCHAR_TO_UTF8(*Input.GenerateShaderName()));
	}

	Output.SerializeShaderCodeValidation();

	ShaderParameterParser.ValidateShaderParameterTypes(Input, InternalState.IsMobileES31(), Output);
	
	if (EnumHasAnyFlags(Input.DebugInfoFlags, EShaderDebugInfoFlags::CompileFromDebugUSF))
	{
		for (const auto& Error : Output.Errors)
		{
			FPlatformMisc::LowLevelOutputDebugStringf(TEXT("%s\n"), *Error.GetErrorStringWithLineMarker());
		}
		ensure(bSuccess);
	}
}

void ModifyWebGPUCompilerInput(FShaderCompilerInput& Input)
{
	Input.Environment.SetDefine(TEXT("IS_VERTEX_SHADER"), Input.Target.GetFrequency() == SF_Vertex ? 1 : 0);
	Input.Environment.SetDefine(TEXT("IS_PIXEL_SHADER"), Input.Target.GetFrequency() == SF_Pixel ? 1 : 0);
	Input.Environment.SetDefine(TEXT("IS_COMPUTE_SHADER"), Input.Target.GetFrequency() == SF_Compute ? 1 : 0);

	//	FWebGPUShaderCompilerInternalState InternalState(Input, nullptr);
	Input.Environment.SetDefine(TEXT("OVERRIDE_PLATFORMCOMMON_USH"), 1);
	Input.Environment.SetDefine(TEXT("COMPILER_HLSLCC"), 1);
	//	Input.Environment.SetDefine(TEXT("COMPILER_VULKAN"), 1);
		//if (InternalState.IsMobileES31())
	{
		Input.Environment.SetDefine(TEXT("ES3_1_PROFILE"), 1);
		//		Input.Environment.SetDefine(TEXT("VULKAN_PROFILE"), 1);
	}
	//else if (InternalState.IsSM6())
	//{
	//	Input.Environment.SetDefine(TEXT("VULKAN_PROFILE_SM6"), 1);
	//}
	//else if (InternalState.IsSM5())
	//{
	//	Input.Environment.SetDefine(TEXT("VULKAN_PROFILE_SM5"), 1);
	//}
	Input.Environment.SetDefine(TEXT("row_major"), TEXT(""));

	Input.Environment.SetDefine(TEXT("COMPILER_SUPPORTS_ATTRIBUTES"), (uint32)1);
	Input.Environment.SetDefine(TEXT("COMPILER_SUPPORTS_DUAL_SOURCE_BLENDING_SLOT_DECORATION"), (uint32)0);
	Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_ROV"), 0); // Disabled until DXC->SPRIV ROV support is implemented

	if (Input.Environment.CompilerFlags.Contains(CFLAG_ForceFullFloatPrecision))
	{
		Input.Environment.SetDefine(TEXT("FORCE_FLOATS"), (uint32)1);
	}

	if (Input.Environment.CompilerFlags.Contains(CFLAG_InlineRayTracing))
	{
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_INLINE_RAY_TRACING"), 1);
	}

	if (Input.Environment.CompilerFlags.Contains(CFLAG_AllowRealTypes))
	{
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_REAL_TYPES"), 1);
	}

	// We have ETargetEnvironment::Vulkan_1_1 by default as a min spec now
	{
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_SM6_0_WAVE_OPERATIONS"), 1);
		//		Input.Environment.SetDefine(TEXT("VULKAN_SUPPORTS_SUBGROUP_SIZE_CONTROL"), 1);
	}

	Input.Environment.SetDefine(TEXT("BINDLESS_SRV_ARRAY_PREFIX"), FShaderParameterParser::kBindlessSRVArrayPrefix);
	Input.Environment.SetDefine(TEXT("BINDLESS_UAV_ARRAY_PREFIX"), FShaderParameterParser::kBindlessUAVArrayPrefix);
	Input.Environment.SetDefine(TEXT("BINDLESS_SAMPLER_ARRAY_PREFIX"), FShaderParameterParser::kBindlessSamplerArrayPrefix);
	//	Input.Environment.SetDefine(TEXT("VULKAN_MAX_BINDLESS_UNIFORM_BUFFERS_PER_STAGE"), VulkanBindless::MaxUniformBuffersPerStage);

		//if (IsAndroidShaderFormat(Input.ShaderFormat))
		//{
		//	// On most Android devices uint64_t is unsupported so we emulate as 2 uint32_t's
		//	Input.Environment.SetDefine(TEXT("EMULATE_VKDEVICEADRESS"), 1);
		//}

	if (Input.IsRayTracingShader())
	{
		// Name of the structure in raytracing shader records in VulkanCommon.usf
		Input.RequiredSymbols.Add(TEXT("HitGroupSystemRootConstants"));

		// Always remove dead code for ray tracing shaders regardless of cvar settings,
		// we can't support multiple entrypoints remaining in the binaries
		Input.Environment.CompilerFlags.Add(CFLAG_RemoveDeadCode);
	}
}


// @todo: share this also?
void PatchSpirvReflectionEntries(FWebGPUSpirv& Spirv)
{
	TMap<uint32, FString> Names;
	struct FDecorations
	{
		uint32 BindingIndex = UINT32_MAX;
		uint32 WordBindingIndex = UINT32_MAX;
		uint32 DescriptorSet = UINT32_MAX;
		uint32 WordDescriptorSet = UINT32_MAX;
	};
	TMap<uint32, FDecorations> Decorations;
	TMap<uint32, uint32> TypePointerUniforms;
	TMap<uint32, uint32> VariableUniformTypes;

	for (FSpirvConstIterator Iter = Spirv.cbegin(); Iter != Spirv.cend(); ++Iter)
	{
		switch (Iter.Opcode())
		{
		case SpvOpName:
		{
			uint32 TargetId = Iter.Operand(1);
			FString Name = ANSI_TO_TCHAR(Iter.OperandAsString(2));
			Names.Add(TargetId, MoveTemp(Name));
		}
		break;
		case SpvOpDecorate:
		{
			uint32 TargetId = Iter.Operand(1);
			SpvDecoration Decoration = Iter.OperandAs<SpvDecoration>(2);
			switch (Decoration)
			{
			case SpvDecorationDescriptorSet:
			{
				uint32 Value = Iter.Operand(3);
				uint32 WordValueIndex = Spirv.GetWordOffset(Iter, 3);
				FDecorations& UBDecoration = Decorations.FindOrAdd(TargetId);
				UBDecoration.DescriptorSet = Value;
				UBDecoration.WordDescriptorSet = WordValueIndex;
				break;
			}
			case SpvDecorationBinding:
			{
				uint32 Value = Iter.Operand(3);
				uint32 WordValueIndex = Spirv.GetWordOffset(Iter, 3);
				FDecorations& UBDecoration = Decorations.FindOrAdd(TargetId);
				UBDecoration.BindingIndex = Value;
				UBDecoration.WordBindingIndex = WordValueIndex;
				break;
			}
			default:
				break;
			}
		}
		break;
		case SpvOpTypePointer:
		{
			uint32 Result = Iter.Operand(1);
			SpvStorageClass Storage = Iter.OperandAs<SpvStorageClass>(2);
			if (Storage == SpvStorageClassUniform || Storage == SpvStorageClassUniformConstant)
			{
				uint32 Type = Iter.Operand(3);
				TypePointerUniforms.Add(Result, Type);
			}
		}
		break;
		case SpvOpVariable:
		{
			uint32 Type = Iter.Operand(1);
			uint32 Id = Iter.Operand(2);
			SpvStorageClass Storage = Iter.OperandAs<SpvStorageClass>(3);
			if (Storage == SpvStorageClassUniform ||
				Storage == SpvStorageClassUniformConstant ||
				Storage == SpvStorageClassStorageBuffer)
			{
				VariableUniformTypes.Add(Id, Type);
			}
		}
		break;
		case SpvOpFunction:
			break;
		default:
			break;
		}
	}

	// Go through all found uniform variables and make sure we found the right info
	for (const auto& Pair : VariableUniformTypes)
	{
		const uint32 VariableId = Pair.Key;
		const FString* FoundVariableName = Names.Find(VariableId);
		if (FoundVariableName)
		{
			const uint32 VariableType = Pair.Value;
			if (FoundVariableName->Len() == 0)
			{
				// Uniform buffer
				uint32 TypePointer = TypePointerUniforms.FindChecked(VariableType);
				const FString* FoundTypeName = Names.Find(TypePointer);
				if (FoundTypeName && FoundTypeName->Len() > 0)
				{
					FWebGPUSpirv::FEntry* FoundEntry = Spirv.GetEntry(*FoundTypeName);
					if (FoundEntry)
					{
						FDecorations& FoundDecorations = Decorations.FindChecked(VariableId);
						FoundEntry->Binding = FoundDecorations.BindingIndex;
						FoundEntry->WordBindingIndex = FoundDecorations.WordBindingIndex;
						FoundEntry->DescriptorSet = FoundDecorations.DescriptorSet;
						FoundEntry->WordDescriptorSetIndex = FoundDecorations.WordDescriptorSet;
					}
				}
			}
			else
			{
				// Standalone global var
				FWebGPUSpirv::FEntry* FoundEntry = Spirv.GetEntry(*FoundVariableName);
				if (FoundEntry)
				{
					FDecorations& FoundDecorations = Decorations.FindChecked(VariableId);
					FoundEntry->Binding = FoundDecorations.BindingIndex;
					FoundEntry->WordBindingIndex = FoundDecorations.WordBindingIndex;
					FoundEntry->DescriptorSet = FoundDecorations.DescriptorSet;
					FoundEntry->WordDescriptorSetIndex = FoundDecorations.WordDescriptorSet;
				}
			}
		}
	}
}
