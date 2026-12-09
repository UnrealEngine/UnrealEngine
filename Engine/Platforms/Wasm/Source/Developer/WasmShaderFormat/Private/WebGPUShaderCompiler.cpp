// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebGPUShaderCompiler.h"
#include "WebGPUGather.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderCompilerCommon.h"
#include "ShaderCompilerCore.h"
#include "ShaderConductorContext.h"
#include "ShaderParameterParser.h"
#include "ShaderPreprocessTypes.h"
#include "SpirvReflectCommon.h"
#include "WebGPUSpirv.h"
#include "WebGPUSpirvPasses.h"
#include "WebGPUTypedBuffers.h"
#include "WebGPUTint.h"
#include "WebShaderCode.h"

namespace UE::WebGPUShaderFormat
{
	static EWebShaderStage GetStage(EShaderFrequency Frequency)
	{
		return Frequency == SF_Pixel ? EWebShaderStage::Pixel : (Frequency == SF_Compute ? EWebShaderStage::Compute : EWebShaderStage::Vertex);
	}

	static uint32 GetBindGroup(EShaderFrequency Frequency)
	{
		return Frequency == SF_Pixel ? 1u : 0u;
	}

	// RWTexture declarations that carry UE_UAV_FORMAT, by name
	static TMap<FString, FString> FindHintedStorageTextures(const FString& Source)
	{
		TMap<FString, FString> Hinted;
		if (!Source.Contains(TEXT("vk::image_format")))
		{
			return Hinted;
		}
		static const FRegexPattern Pattern(TEXT("vk::image_format\\(\\s*\"(\\w+)\"\\s*\\)\\s*\\]\\]\\s*(?:globallycoherent\\s+)?RW\\w+\\s*<[^>]*>\\s*(\\w+)"));
		FRegexMatcher Matcher(Pattern, Source);
		while (Matcher.FindNext())
		{
			Hinted.Add(Matcher.GetCaptureGroup(2), Matcher.GetCaptureGroup(1));
		}
		return Hinted;
	}

	// Texture declarations that carry UE_UNFILTERABLE_SRV, by name; the marker is removed from Source
	static TSet<FString> TakeUnfilterableTextures(FString& Source)
	{
		TSet<FString> Unfilterable;
		static const TCHAR* Marker = TEXT("UE_UNFILTERABLE_SRV_HINT");
		if (!Source.Contains(Marker))
		{
			return Unfilterable;
		}
		const int32 MarkerLen = FCString::Strlen(Marker);
		for (int32 At = Source.Find(Marker, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Source.Find(Marker, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + MarkerLen))
		{
			int32 Cursor = At + MarkerLen;
			auto SkipWhitespace = [&Source, &Cursor]() { while (Cursor < Source.Len() && FChar::IsWhitespace(Source[Cursor])) { ++Cursor; } };
			auto TakeIdentifier = [&Source, &Cursor]()
			{
				const int32 Start = Cursor;
				while (Cursor < Source.Len() && (FChar::IsAlnum(Source[Cursor]) || Source[Cursor] == TEXT('_'))) { ++Cursor; }
				return Source.Mid(Start, Cursor - Start);
			};
			SkipWhitespace();
			if (!TakeIdentifier().StartsWith(TEXT("Texture")))
			{
				continue;
			}
			SkipWhitespace();
			if (Cursor < Source.Len() && Source[Cursor] == TEXT('<'))
			{
				Cursor = Source.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Cursor) + 1;
				SkipWhitespace();
			}
			const FString Name = TakeIdentifier();
			if (!Name.IsEmpty())
			{
				Unfilterable.Add(Name);
			}
		}
		Source.ReplaceInline(Marker, TEXT(""), ESearchCase::CaseSensitive);
		return Unfilterable;
	}

	struct FWgslDeclaration
	{
		uint32 Group = 0;
		uint32 Binding = 0;
		FString AddressSpace;
		FString Name;
		FString Type;
		int32 TypeOffset = 0;
	};

	// Tint's `@group(G) @binding(B) var<...> Name : Type;` lines
	static TArray<FWgslDeclaration> ParseWgslDeclarations(const FString& Wgsl)
	{
		TArray<FWgslDeclaration> Declarations;
		int32 LineStart = 0;
		while (LineStart < Wgsl.Len())
		{
			int32 LineEnd = Wgsl.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, LineStart);
			if (LineEnd == INDEX_NONE)
			{
				LineEnd = Wgsl.Len();
			}
			const FStringView Line = FStringView(Wgsl).Mid(LineStart, LineEnd - LineStart);
			if (Line.StartsWith(TEXT("@group(")))
			{
				const FString LineString(Line);
				FWgslDeclaration Declaration;
				Declaration.Group = FCString::Atoi(*LineString + 7);
				const int32 BindingAt = LineString.Find(TEXT("@binding("));
				const int32 VarAt = LineString.Find(TEXT(" var"));
				const int32 ColonAt = VarAt != INDEX_NONE ? LineString.Find(TEXT(":"), ESearchCase::CaseSensitive, ESearchDir::FromStart, VarAt) : INDEX_NONE;
				if (BindingAt != INDEX_NONE && ColonAt != INDEX_NONE)
				{
					Declaration.Binding = FCString::Atoi(*LineString + BindingAt + 9);
					int32 NameAt = VarAt + 4;
					if (LineString[NameAt] == TEXT('<'))
					{
						const int32 Close = LineString.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, NameAt);
						Declaration.AddressSpace = LineString.Mid(NameAt + 1, Close - NameAt - 1).TrimStartAndEnd();
						NameAt = Close + 1;
					}
					Declaration.Name = LineString.Mid(NameAt, ColonAt - NameAt).TrimStartAndEnd();
					int32 TypeAt = ColonAt + 1;
					while (TypeAt < LineString.Len() && LineString[TypeAt] == TEXT(' '))
					{
						++TypeAt;
					}
					Declaration.TypeOffset = LineStart + TypeAt;
					Declaration.Type = LineString.Mid(TypeAt);
					Declaration.Type.RemoveFromEnd(TEXT(";"));
					Declaration.Type.TrimEndInline();
					Declarations.Add(MoveTemp(Declaration));
				}
			}
			LineStart = LineEnd + 1;
		}
		return Declarations;
	}

	static EWebTextureViewDimension ParseViewDimension(FStringView Type)
	{
		if (Type.Contains(TEXT("cube_array"))) { return EWebTextureViewDimension::CubeArray; }
		if (Type.Contains(TEXT("cube"))) { return EWebTextureViewDimension::Cube; }
		if (Type.Contains(TEXT("2d_array"))) { return EWebTextureViewDimension::D2Array; }
		if (Type.Contains(TEXT("3d"))) { return EWebTextureViewDimension::D3; }
		if (Type.Contains(TEXT("1d"))) { return EWebTextureViewDimension::D1; }
		return EWebTextureViewDimension::D2;
	}

	// Fills the binding's WebGPU type from its WGSL declaration
	static bool DescribeFromWgsl(const FWgslDeclaration& Declaration, FWebShaderBinding& Binding, FString& OutError)
	{
		const FString& Type = Declaration.Type;
		if (Type.StartsWith(TEXT("sampler_comparison")))
		{
			Binding.Kind = EWebBindingKind::Sampler;
			Binding.SamplerType = EWebSamplerBindingType::Comparison;
		}
		else if (Type.StartsWith(TEXT("sampler")))
		{
			Binding.Kind = EWebBindingKind::Sampler;
			Binding.SamplerType = EWebSamplerBindingType::Filtering;
		}
		else if (Type.StartsWith(TEXT("texture_storage_")))
		{
			Binding.Kind = EWebBindingKind::StorageTexture;
			Binding.ViewDimension = ParseViewDimension(Type);
			const int32 Open = Type.Find(TEXT("<"));
			const int32 Comma = Type.Find(TEXT(","));
			if (Open == INDEX_NONE || Comma == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("unexpected storage texture declaration '%s'"), *Type);
				return false;
			}
			const FString Format = Type.Mid(Open + 1, Comma - Open - 1).TrimStartAndEnd();
			const FString Access = Type.Mid(Comma + 1).Replace(TEXT(">"), TEXT("")).TrimStartAndEnd();
			Binding.StorageFormat = UE::WebShaderCode::FindTexelFormat(FAnsiStringView(TCHAR_TO_ANSI(*Format)));
			if (Binding.StorageFormat == EWebTexelFormat::Unknown)
			{
				OutError = FString::Printf(TEXT("unknown storage texel format '%s'"), *Format);
				return false;
			}
			const int32 FormatAt = Declaration.Type.Find(Format, ESearchCase::CaseSensitive, ESearchDir::FromStart, Open);
			Binding.StorageFormatOffset = uint32(Declaration.TypeOffset + FormatAt);
			Binding.StorageFormatLength = uint8(Format.Len());
			Binding.Access = Access == TEXT("read") ? EWebStorageAccess::ReadOnly : (Access == TEXT("write") ? EWebStorageAccess::WriteOnly : EWebStorageAccess::ReadWrite);
		}
		else if (Type.StartsWith(TEXT("texture_")))
		{
			Binding.Kind = EWebBindingKind::SampledTexture;
			Binding.ViewDimension = ParseViewDimension(Type);
			if (Type.StartsWith(TEXT("texture_multisampled")) || Type.StartsWith(TEXT("texture_depth_multisampled")))
			{
				Binding.Flags |= EWebBindingFlags::Multisampled;
			}
			if (Type.StartsWith(TEXT("texture_depth")))
			{
				Binding.SampleType = EWebTextureSampleType::Depth;
			}
			else if (Type.Contains(TEXT("<i32")))
			{
				Binding.SampleType = EWebTextureSampleType::Sint;
			}
			else if (Type.Contains(TEXT("<u32")))
			{
				Binding.SampleType = EWebTextureSampleType::Uint;
			}
			else
			{
				Binding.SampleType = EWebTextureSampleType::Float;
			}
		}
		else if (Declaration.AddressSpace == TEXT("uniform"))
		{
			Binding.Kind = EWebBindingKind::UniformBuffer;
			Binding.BufferKind = EWebBufferKind::Uniform;
		}
		else if (Declaration.AddressSpace.StartsWith(TEXT("storage")))
		{
			Binding.Kind = EWebBindingKind::StorageBuffer;
			Binding.BufferKind = Declaration.AddressSpace.Contains(TEXT("read_write")) ? EWebBufferKind::Storage : EWebBufferKind::ReadOnlyStorage;
		}
		else
		{
			OutError = FString::Printf(TEXT("unexpected binding declaration '%s : %s'"), *Declaration.Name, *Type);
			return false;
		}
		return true;
	}

	static void DescribeStageVariable(const SpvReflectInterfaceVariable& Variable, const FSpirvModuleInfo& Info, uint32 Location, FWebStageVariable& Out)
	{
		Out.Location = uint8(Location);
		const bool bFloat = Variable.type_description && (Variable.type_description->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT) != 0;
		Out.ComponentType = bFloat ? EWebComponentType::Float : (Variable.numeric.scalar.signedness ? EWebComponentType::Sint : EWebComponentType::Uint);
		Out.NumComponents = uint8(FMath::Max<uint32>(Variable.numeric.vector.component_count, 1));
		if (Info.HasDecoration(Variable.spirv_id, 14) || !bFloat)
		{
			Out.Interpolation = EWebInterpolation::Flat;
		}
		else if (Info.HasDecoration(Variable.spirv_id, 13))
		{
			Out.Interpolation = EWebInterpolation::Linear;
		}
		if (Info.HasDecoration(Variable.spirv_id, 16))
		{
			Out.Sampling = EWebInterpolationSampling::Centroid;
		}
		else if (Info.HasDecoration(Variable.spirv_id, 17))
		{
			Out.Sampling = EWebInterpolationSampling::Sample;
		}
	}

	static void AddStageVariables(TConstArrayView<SpvReflectInterfaceVariable*> Variables, const FSpirvModuleInfo& Info, TArray<FWebStageVariable>& Out)
	{
		for (const SpvReflectInterfaceVariable* Variable : Variables)
		{
			if ((Variable->decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN) != 0 || Variable->location == UINT32_MAX)
			{
				continue;
			}
			uint32 NumLocations = FMath::Max<uint32>(Variable->numeric.matrix.column_count, 1);
			for (uint32 Dim = 0; Dim < Variable->array.dims_count; ++Dim)
			{
				NumLocations *= FMath::Max<uint32>(Variable->array.dims[Dim], 1);
			}
			for (uint32 Index = 0; Index < NumLocations; ++Index)
			{
				DescribeStageVariable(*Variable, Info, Variable->location + Index, Out.AddDefaulted_GetRef());
			}
		}
		Out.Sort([](const FWebStageVariable& A, const FWebStageVariable& B) { return A.Location < B.Location; });
	}

	static bool CompileShaderInternal(const FShaderCompilerInput& Input, FString Source, FShaderCompilerOutput& Output)
	{
		Output.bSucceeded = true;

		const EShaderFrequency Frequency = static_cast<EShaderFrequency>(Input.Target.Frequency);
		if (Frequency != SF_Vertex && Frequency != SF_Pixel && Frequency != SF_Compute)
		{
			Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("WebGPU has no %s stage"), GetShaderFrequencyString(Frequency))));
			return false;
		}

		FShaderParameterParser::FPlatformConfiguration ParserConfiguration;
		FShaderParameterParser Parser(ParserConfiguration);
		if (!Parser.ParseAndModify(Input, Output.Errors, Source))
		{
			return false;
		}
		if (Parser.DidModifyShader())
		{
			UE::ShaderCompilerCommon::ApplyFinalShaderSource(Output, Input, Source);
		}
		const TMap<FString, FString> HintedStorageTextures = FindHintedStorageTextures(Source);
		const TSet<FString> UnfilterableTextures = TakeUnfilterableTextures(Source);

		CrossCompiler::FShaderConductorContext Compiler;
		const FShaderSource::FStringType AnsiSource(Source);
		TArray<FString> ExtraDxcArgs;
		ExtraDxcArgs.Add(TEXT("-fspv-use-legacy-buffer-matrix-order"));
		if (!Compiler.LoadSource(AnsiSource, Input.VirtualSourceFilePath, Input.EntryPointName, Frequency, nullptr, &ExtraDxcArgs))
		{
			Compiler.FlushErrors(Output.Errors);
			return false;
		}

		CrossCompiler::FShaderConductorOptions Options(Input.Environment.CompilerFlags);
		Options.TargetEnvironment = CrossCompiler::FShaderConductorOptions::ETargetEnvironment::Vulkan_1_1;
		Options.bDisableScalarBlockLayout = true;
		Options.bEnable16bitTypes = false;
		Options.bForceStorageImageFormat = true;
		TArray<uint32> Spirv;
		if (!Compiler.CompileHlslToSpirv(Options, Spirv))
		{
			Compiler.FlushErrors(Output.Errors);
			return false;
		}

		spv_reflect::ShaderModule Reflection(Spirv.Num() * sizeof(uint32), Spirv.GetData());
		if (Reflection.GetResult() != SPV_REFLECT_RESULT_SUCCESS)
		{
			Output.Errors.Add(FShaderCompilerError(TEXT("WebGPU: SPIRV-Reflect failed")));
			return false;
		}
		FSpirvReflectBindings Bindings;
		Bindings.GatherInputAttributes(Reflection);
		Bindings.GatherOutputAttributes(Reflection);
		Bindings.GatherDescriptorBindings(Reflection);
		if (Frequency == SF_Vertex)
		{
			Bindings.AssignInputAttributeLocationsBySemanticIndex(Reflection, CrossCompiler::FShaderConductorContext::GetIdentifierTable().InputAttribute);
		}
		if (Bindings.InputAttachments.Num() || Bindings.AccelerationStructures.Num() || Bindings.PushConstants.Num())
		{
			Output.Errors.Add(FShaderCompilerError(TEXT("WebGPU: subpass inputs, acceleration structures and push constants have no WebGPU equivalent")));
			return false;
		}

		const uint32 Group = GetBindGroup(Frequency);
		const FString GlobalsName(CrossCompiler::FShaderConductorContext::GetIdentifierTable().GlobalsUniformBuffer);
		TArray<FWebShaderBinding> Table;
		TArray<uint32> TableVariables;
		TBitArray<> UsedUniformBufferSlots;
		UsedUniformBufferSlots.Init(false, 32);
		uint32 NextBinding = 0;
		auto Assign = [&](const SpvReflectDescriptorBinding* Binding, EWebBindingKind Kind, uint16 UEIndex) -> FWebShaderBinding&
		{
			const uint32 Number = NextBinding++;
			Reflection.ChangeDescriptorBindingNumbers(Binding, Number, Group);
			FWebShaderBinding& Entry = Table.AddDefaulted_GetRef();
			TableVariables.Add(Binding->spirv_id);
			Entry.Group = uint8(Group);
			Entry.Binding = uint8(Number);
			Entry.Kind = Kind;
			Entry.UEIndex = UEIndex;
			return Entry;
		};

		int32 NumCBs = 0;
		for (const SpvReflectDescriptorBinding* Binding : Bindings.UniformBuffers)
		{
			if (GlobalsName != Binding->name)
			{
				continue;
			}
			uint32 PackedGlobalsSize = 0;
			for (uint32 MemberIndex = 0; MemberIndex < Binding->block.member_count; ++MemberIndex)
			{
				const SpvReflectBlockVariable& Member = Binding->block.members[MemberIndex];
				HandleReflectedGlobalConstantBufferMember(Input, Parser, FString(Member.name), 0, Member.absolute_offset, Member.size, Output);
				PackedGlobalsSize = FMath::Max<uint32>(PackedGlobalsSize, Member.absolute_offset + Member.size);
			}
			FWebShaderBinding& Entry = Assign(Binding, EWebBindingKind::UniformBuffer, 0);
			Entry.Flags |= EWebBindingFlags::PackedGlobals;
			Entry.MinBindingSize = Align(FMath::Max<uint32>(PackedGlobalsSize, Binding->block.padded_size), 16u);
			UsedUniformBufferSlots[0] = true;
			NumCBs = 1;
		}
		for (const SpvReflectDescriptorBinding* Binding : Bindings.UniformBuffers)
		{
			if (GlobalsName == Binding->name)
			{
				continue;
			}
			const FString Name(Binding->name);
			const int32 Slot = NumCBs++;
			if (Slot >= UsedUniformBufferSlots.Num())
			{
				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("WebGPU: more than %d uniform buffers in one stage"), UsedUniformBufferSlots.Num())));
				return false;
			}

			HandleReflectedUniformBuffer(Input, Name, Slot, Output);
			AddShaderValidationUBSize(uint16(Slot), Binding->block.padded_size, Output);
			const EUniformBufferMemberReflectionReason Reason = ShouldReflectUniformBufferMembers(Input, Name);
			if (Reason != EUniformBufferMemberReflectionReason::None)
			{
				for (uint32 MemberIndex = 0; MemberIndex < Binding->block.member_count; ++MemberIndex)
				{
					const SpvReflectBlockVariable& Member = Binding->block.members[MemberIndex];
					if ((Member.flags & SPV_REFLECT_VARIABLE_FLAGS_UNUSED) == 0)
					{
						HandleReflectedUniformBufferConstantBufferMember(Input, Reason, Name, Slot, FString(Member.name), Member.absolute_offset, Member.size, Output);
					}
				}
			}
			UsedUniformBufferSlots[Slot] = true;
			FWebShaderBinding& Entry = Assign(Binding, EWebBindingKind::UniformBuffer, uint16(Slot));
			Entry.MinBindingSize = Align(Binding->block.padded_size, 16u);
		}

		int32 NumSRVs = 0;
		TSet<int32> UnfilterableEntries;
		for (const SpvReflectDescriptorBinding* Binding : Bindings.TextureSRVs)
		{
			HandleReflectedShaderResource(FString(Binding->name), NumSRVs, Output);
			Assign(Binding, EWebBindingKind::SampledTexture, uint16(NumSRVs++));
			if (UnfilterableTextures.Contains(FString(Binding->name)))
			{
				UnfilterableEntries.Add(Table.Num() - 1);
			}
		}
		for (const SpvReflectDescriptorBinding* Binding : Bindings.SBufferSRVs)
		{
			HandleReflectedShaderResource(FString(Binding->name), NumSRVs, Output);
			FWebShaderBinding& Entry = Assign(Binding, EWebBindingKind::StorageBuffer, uint16(NumSRVs++));
			Entry.MinBindingSize = Binding->block.size;
		}
		for (const SpvReflectDescriptorBinding* Binding : Bindings.TBufferSRVs)
		{
			HandleReflectedShaderResource(FString(Binding->name), NumSRVs, Output);
			FWebShaderBinding& Entry = Assign(Binding, EWebBindingKind::StorageBuffer, uint16(NumSRVs++));
			Entry.Flags |= EWebBindingFlags::TypedBuffer;
		}
		int32 NumSamplers = 0;
		for (const SpvReflectDescriptorBinding* Binding : Bindings.Samplers)
		{
			HandleReflectedShaderSampler(FString(Binding->name), NumSamplers, Output);
			Assign(Binding, EWebBindingKind::Sampler, uint16(NumSamplers++));
		}
		int32 NumUAVs = 0;
		for (const SpvReflectDescriptorBinding* Binding : Bindings.SBufferUAVs)
		{
			HandleReflectedShaderUAV(FString(Binding->name), NumUAVs, Output);
			FWebShaderBinding& Entry = Assign(Binding, EWebBindingKind::StorageBuffer, uint16(NumUAVs++));
			Entry.MinBindingSize = Binding->block.size;
		}
		for (const SpvReflectDescriptorBinding* Binding : Bindings.TBufferUAVs)
		{
			HandleReflectedShaderUAV(FString(Binding->name), NumUAVs, Output);
			FWebShaderBinding& Entry = Assign(Binding, EWebBindingKind::StorageBuffer, uint16(NumUAVs++));
			Entry.Flags |= EWebBindingFlags::TypedBuffer;
		}
		for (const SpvReflectDescriptorBinding* Binding : Bindings.TextureUAVs)
		{
			HandleReflectedShaderUAV(FString(Binding->name), NumUAVs, Output);
			FWebShaderBinding& Entry = Assign(Binding, EWebBindingKind::StorageTexture, uint16(NumUAVs++));
			Entry.StorageFormatSource = HintedStorageTextures.Contains(FString(Binding->name)) ? EWebStorageFormatSource::Hinted : EWebStorageFormatSource::Default;
		}
		Output.NumTextureSamplers = NumSamplers;
		if (NextBinding > 255)
		{
			Output.Errors.Add(FShaderCompilerError(TEXT("WebGPU: more than 255 bindings in one stage")));
			return false;
		}

		// Uniform block members declared as UBO_ constant buffers bind as uniform buffers (the resource table's UniformBlockMap)
		bool bSupportsUniformBufferObjects = false;
		Input.Environment.GetCompileArgument(TEXT("PLATFORM_SUPPORTS_UNIFORM_BUFFER_OBJECTS"), bSupportsUniformBufferObjects);
		FShaderCompilerResourceTable CompilerResourceTable;
		if (!BuildResourceTableMapping(Input.Environment.ResourceTableMap, Input.Environment.UniformBufferMap, UsedUniformBufferSlots, Output.ParameterMap, CompilerResourceTable, bSupportsUniformBufferObjects))
		{
			Output.Errors.Add(FShaderCompilerError(TEXT("WebGPU: internal error in BuildResourceTableMapping")));
			return false;
		}
		FShaderResourceTable ResourceTable;
		UE::ShaderCompilerCommon::BuildShaderResourceTable(CompilerResourceTable, ResourceTable);
		CullGlobalUniformBuffers(Input.Environment.UniformBufferMap, Output.ParameterMap);

		TArray<FWebStageVariable> VertexInputs;
		TArray<FWebStageVariable> StageInputs;
		TArray<FWebStageVariable> StageOutputs;
		uint32 WorkgroupSize[3] = { 1, 1, 1 };
		Spirv = TArray<uint32>(Reflection.GetCode(), Reflection.GetCodeSize() / sizeof(uint32));
		FSpirvModuleInfo Info = ScanSpirv(Spirv);
		if (Frequency == SF_Vertex)
		{
			AddStageVariables(Bindings.InputAttributes, Info, VertexInputs);
			AddStageVariables(Bindings.OutputAttributes, Info, StageOutputs);
		}
		else if (Frequency == SF_Pixel)
		{
			AddStageVariables(Bindings.InputAttributes, Info, StageInputs);
			AddStageVariables(Bindings.OutputAttributes, Info, StageOutputs);
			UE::ShaderCompilerCommon::ValidateVaryingComponentCount(Input, CountUserVaryingComponents(Reflection), Output);
		}
		else if (Reflection.GetEntryPointCount() > 0)
		{
			const SpvReflectEntryPoint& EntryPoint = Reflection.GetShaderModule().entry_points[0];
			WorkgroupSize[0] = FMath::Max<uint32>(EntryPoint.local_size.x, 1);
			WorkgroupSize[1] = FMath::Max<uint32>(EntryPoint.local_size.y, 1);
			WorkgroupSize[2] = FMath::Max<uint32>(EntryPoint.local_size.z, 1);
			const uint32 NumInvocations = WorkgroupSize[0] * WorkgroupSize[1] * WorkgroupSize[2];
			const EShaderPlatform Platform = EShaderPlatform(Input.Target.Platform);
			if (Platform < SP_NumPlatforms && FDataDrivenShaderPlatformInfo::IsValid(Platform) && NumInvocations > FDataDrivenShaderPlatformInfo::GetMaxComputeWorkgroupInvocations(Platform))
			{
				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("WebGPU: %u threads per group (%ux%ux%u) exceed the platform's MaxComputeWorkgroupInvocations (%u); the shader needs a smaller group or a ShouldCompilePermutation that reads the limit"),
					NumInvocations, WorkgroupSize[0], WorkgroupSize[1], WorkgroupSize[2], FDataDrivenShaderPlatformInfo::GetMaxComputeWorkgroupInvocations(Platform))));
				return false;
			}
		}

		for (const TPair<uint32, FSpirvResourceUse>& Use : Info.Uses)
		{
			const FSpirvImageType* Image = Info.ImageVariables.Find(Use.Key);
			if (Use.Value.bAtomic && (!Image || Image->Dim != 5))
			{
				Output.Errors.Add(FShaderCompilerError(TEXT("WebGPU: texture atomics (Interlocked* on a RWTexture) have no WGSL equivalent; the permutation must be excluded by a capability (bSupportsTextureAtomics / bSupportsVolumeTextureAtomics)")));
				return false;
			}
		}

		DecorateStorageImageAccess(Spirv, Info);
		{
			const ANSICHAR* StripArgs[] = { "--strip-reflect", "--eliminate-dead-variables" };
			if (!Compiler.OptimizeSpirv(Spirv, StripArgs, UE_ARRAY_COUNT(StripArgs)))
			{
				Compiler.FlushErrors(Output.Errors);
				Output.Errors.Add(FShaderCompilerError(TEXT("WebGPU: failed to strip the SPIR-V reflection instructions")));
				return false;
			}
		}
		RemoveUnsupportedExecutionModes(Spirv);
		SpirvPasses::CollapseSwitchForwarders(Spirv);
		SpirvPasses::DropImageGatherExtended(Spirv);
		TBitArray<> DeviceScopePromoted;
		uint32 PromotedScope = 0;
		const int32 NumPromotedBarriers = SpirvPasses::PromoteMemoryBarriers(Spirv, DeviceScopePromoted, PromotedScope);
		const int32 NumNarrowedBarriers = SpirvPasses::NarrowBarrierMemoryScope(Spirv);
		SpirvPasses::ClampNonFiniteConstants(Spirv);
		SpirvPasses::NormalizeFragmentInterpolation(Spirv);
		SpirvPasses::GiveStorageImagesAFormat(Spirv);
		SpirvPasses::SelectDynamicLocalStores(Spirv);

		TArray<FLoweredTypedBuffer> TypedBuffers;
		{
			FString Error;
			if (!LowerTypedBuffers(Spirv, TypedBuffers, Error))
			{
				Output.Errors.Add(FShaderCompilerError(*(TEXT("WebGPU: typed buffer lowering: ") + Error)));
				return false;
			}
		}

		FString Wgsl;
		FString TintError;
		TBitArray<> DroppedPromoted(false, NumPromotedBarriers);
		int32 NumDroppedBarriers = 0;
		ETintResult TintResult = TranslateSpirvToWgsl(Spirv, Wgsl, TintError);
		// Tint gaps a rewrite of the module avoids, each tried at most once and only when Tint reports it
		if (TintResult == ETintResult::ShaderFailed)
		{
			TArray<uint32> Rewritten = Spirv;
			bool bHidConstants = false;
			bool bCarried = false;
			bool bScalarized = false;
			bool bTriedBarrierDrop = false;
			const TCHAR* const UniformityError = TEXT("must only be called from uniform control flow");
			for (;;)
			{
				if (!bHidConstants && TintError.Contains(TEXT("Failed to convert IR to Program")) && SpirvPasses::HideConstantOperands(Rewritten) > 0)
				{
					bHidConstants = true;
				}
				else if (!bCarried && TintError.Contains(TEXT("is not in scope")) && SpirvPasses::CarryLoopValuesThroughVariables(Rewritten) > 0)
				{
					bCarried = true;
				}
				else if (!bScalarized && TintError.Contains(TEXT("vector_element_pointer")) && SpirvPasses::ScalarizeAtomicVectorBuffers(Rewritten) > 0)
				{
					bScalarized = true;
				}
				else if (!bTriedBarrierDrop && NumPromotedBarriers > 0 && TintError.Contains(UniformityError))
				{
					bTriedBarrierDrop = true;

					FString TrialWgsl;
					FString TrialError;
					TArray<uint32> Trial = Rewritten;
					SpirvPasses::DropPromotedBarriers(Trial, PromotedScope, TBitArray<>(true, NumPromotedBarriers));
					if (TranslateSpirvToWgsl(Trial, TrialWgsl, TrialError) == ETintResult::ShaderFailed && TrialError.Contains(UniformityError))
					{
						break;
					}

					for (int32 Index = 0; Index < NumPromotedBarriers; ++Index)
					{
						TBitArray<> AllButThis(true, NumPromotedBarriers);
						AllButThis[Index] = false;
						Trial = Rewritten;
						SpirvPasses::DropPromotedBarriers(Trial, PromotedScope, AllButThis);
						TrialError.Reset();
						const bool bIsNonUniform = TranslateSpirvToWgsl(Trial, TrialWgsl, TrialError) == ETintResult::ShaderFailed && TrialError.Contains(UniformityError);
						DroppedPromoted[Index] = bIsNonUniform;
					}

					NumDroppedBarriers = SpirvPasses::DropPromotedBarriers(Rewritten, PromotedScope, DroppedPromoted);
					if (NumDroppedBarriers == 0)
					{
						break;
					}
				}
				else
				{
					break;
				}
				FString RetryError;
				TintResult = TranslateSpirvToWgsl(Rewritten, Wgsl, RetryError);
				if (TintResult != ETintResult::ShaderFailed)
				{
					if (TintResult == ETintResult::Translated)
					{
						Spirv = MoveTemp(Rewritten);
					}
					else
					{
						TintError = MoveTemp(RetryError);
					}
					break;
				}
				TintError = MoveTemp(RetryError);
			}
		}

		if (NumDroppedBarriers > 0 && TintResult == ETintResult::Translated)
		{
			Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("warning: WebGPU: %d memory-only barrier(s) on non-uniform paths dropped (WGSL has no memory-only barrier)"), NumDroppedBarriers)));
		}

		int32 DeviceScopeBarriers = NumNarrowedBarriers;
		for (int32 Index = 0; Index < NumPromotedBarriers; ++Index)
		{
			DeviceScopeBarriers += DeviceScopePromoted[Index] && !DroppedPromoted[Index] ? 1 : 0;
		}

		if (DeviceScopeBarriers > 0 && TintResult == ETintResult::Translated)
		{
			Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("warning: WebGPU: %d device-scope barrier(s) written at workgroup scope (WGSL has no cross-workgroup barrier)"), DeviceScopeBarriers)));
		}
		if (Input.DumpDebugInfoEnabled())
		{
			FFileHelper::SaveArrayToFile(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Spirv.GetData()), Spirv.Num() * sizeof(uint32)), *FPaths::Combine(Input.DumpDebugInfoPath, TEXT("Output.spv")));
			if (TintResult == ETintResult::Translated)
			{
				FFileHelper::SaveStringToFile(Wgsl, *FPaths::Combine(Input.DumpDebugInfoPath, TEXT("Output.wgsl")));
			}
		}
		if (TintResult != ETintResult::Translated)
		{
			Output.Errors.Add(FShaderCompilerError(*TintError));
			return false;
		}

		if (TypedBuffers.Num() > 0)
		{
			TArray<FString> VariableNames;
			const TArray<FWgslDeclaration> TintDeclarations = ParseWgslDeclarations(Wgsl);
			for (FLoweredTypedBuffer& Buffer : TypedBuffers)
			{
				const FWgslDeclaration* Declaration = TintDeclarations.FindByPredicate([&Buffer](const FWgslDeclaration& D) { return D.Group == Buffer.DescriptorSet && D.Binding == Buffer.Binding; });
				VariableNames.Add(Declaration ? Declaration->Name : FString());
				const int32 Index = Table.IndexOfByPredicate([&Buffer](const FWebShaderBinding& B) { return B.Group == Buffer.DescriptorSet && B.Binding == Buffer.Binding; });
				if (Index != INDEX_NONE)
				{
					Table[Index].TypedBufferSlot = uint8(Buffer.Slot);
				}
			}
			FString Error;
			if (!GenerateTypedBufferWgsl(Wgsl, TypedBuffers, VariableNames, Error))
			{
				Output.Errors.Add(FShaderCompilerError(*(TEXT("WebGPU: typed buffer lowering: ") + Error)));
				return false;
			}
			if (ValidateWgsl(Wgsl, Error) != ETintResult::Translated)
			{
				Output.Errors.Add(FShaderCompilerError(*(TEXT("WebGPU: typed buffer lowering: ") + Error)));
				if (Input.DumpDebugInfoEnabled())
				{
					FFileHelper::SaveStringToFile(Wgsl, *FPaths::Combine(Input.DumpDebugInfoPath, TEXT("Rejected.wgsl")));
				}
				return false;
			}
		}

		TArray<int32> Declared;
		for (const FWgslDeclaration& Declaration : ParseWgslDeclarations(Wgsl))
		{
			const int32 Index = Table.IndexOfByPredicate([&Declaration](const FWebShaderBinding& Binding)
			{
				return Binding.Group == Declaration.Group && Binding.Binding == Declaration.Binding;
			});
			if (Index == INDEX_NONE)
			{
				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("WebGPU: @group(%u) @binding(%u) has no reflected binding"), Declaration.Group, Declaration.Binding)));
				return false;
			}
			FWebShaderBinding& Entry = Table[Index];
			const EWebBindingKind Reflected = Entry.Kind;
			FString Error;
			if (!DescribeFromWgsl(Declaration, Entry, Error))
			{
				Output.Errors.Add(FShaderCompilerError(*(TEXT("WebGPU: ") + Error)));
				return false;
			}
			if (Entry.Kind != Reflected)
			{
				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("WebGPU: binding '%s' reflected as kind %d but declared as '%s'"), *Declaration.Name, int32(Reflected), *Declaration.Type)));
				return false;
			}
			Declared.Add(Index);
		}

		for (int32 Index = 0; Index < Table.Num(); ++Index)
		{
			FWebShaderBinding& Entry = Table[Index];
			const FSpirvResourceUse* Use = Info.Uses.Find(TableVariables[Index]);
			if (Use && Use->bImplicitLod && Frequency == SF_Pixel)
			{
				Entry.Flags |= EWebBindingFlags::ImplicitLodSampled;
			}
			if (Entry.Kind == EWebBindingKind::SampledTexture && Entry.SampleType == EWebTextureSampleType::Float)
			{
				const bool bFilterable = Use && Use->bSampled && !UnfilterableEntries.Contains(Index);
				Entry.SampleType = bFilterable ? EWebTextureSampleType::Float : EWebTextureSampleType::UnfilterableFloat;
				Entry.SampleClass = bFilterable ? EWebSampleClass::BindTime : EWebSampleClass::Static;
			}
			else if (Entry.Kind == EWebBindingKind::Sampler && Entry.SamplerType == EWebSamplerBindingType::Filtering)
			{
				Entry.SampleClass = EWebSampleClass::BindTime;
			}
		}

		TArray<FWebTextureSamplerPair> Pairs;
		for (const TPair<uint32, uint32>& Pair : Info.TextureSamplerPairs)
		{
			const int32 Texture = TableVariables.IndexOfByKey(Pair.Key);
			const int32 Sampler = TableVariables.IndexOfByKey(Pair.Value);
			if (Texture != INDEX_NONE && Sampler != INDEX_NONE && Declared.Contains(Texture) && Declared.Contains(Sampler))
			{
				Pairs.Add({ uint16(Texture), uint16(Sampler) });
			}
		}

		for (const FWebTextureSamplerPair& Pair : Pairs)
		{
			const FWebShaderBinding& Texture = Table[Pair.Texture];
			if (Texture.SampleType == EWebTextureSampleType::Sint || Texture.SampleType == EWebTextureSampleType::Uint || Texture.SampleType == EWebTextureSampleType::UnfilterableFloat)
			{
				Table[Pair.Sampler].SamplerType = EWebSamplerBindingType::NonFiltering;
				Table[Pair.Sampler].SampleClass = EWebSampleClass::Static;
			}
		}

		for (const FWebTextureSamplerPair& Pair : Pairs)
		{
			const FWebShaderBinding& Texture = Table[Pair.Texture];
			const FWebShaderBinding& Sampler = Table[Pair.Sampler];
			if (Sampler.SamplerType == EWebSamplerBindingType::NonFiltering && Texture.SampleType == EWebTextureSampleType::Float)
			{
				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("WebGPU: the sampler at @group(%u) @binding(%u) also samples an unfilterable texture, so it cannot filter the texture at @group(%u) @binding(%u); give that texture its own sampler"),
					Sampler.Group, Sampler.Binding, Texture.Group, Texture.Binding)));
				return false;
			}
		}

		// Tint drops bindings its passes find unused; the table must match the module
		TArray<FWebShaderBinding> KeptTable;
		TArray<int32> Remap;
		Remap.Init(INDEX_NONE, Table.Num());
		for (int32 Index = 0; Index < Table.Num(); ++Index)
		{
			if (Declared.Contains(Index))
			{
				Remap[Index] = KeptTable.Add(Table[Index]);
			}
		}
		for (FWebTextureSamplerPair& Pair : Pairs)
		{
			Pair.Texture = uint16(Remap[Pair.Texture]);
			Pair.Sampler = uint16(Remap[Pair.Sampler]);
		}
		Pairs.Sort([](const FWebTextureSamplerPair& A, const FWebTextureSamplerPair& B) { return A.Texture != B.Texture ? A.Texture < B.Texture : A.Sampler < B.Sampler; });

		{
			TArray<FGatherDeclaration> GatherDeclarations;
			for (const FWgslDeclaration& Declaration : ParseWgslDeclarations(Wgsl))
			{
				GatherDeclarations.Add({ Declaration.Group, Declaration.Binding, Declaration.AddressSpace, Declaration.Name, Declaration.Type });
			}
			FString GatheredWgsl = Wgsl;
			TArray<FWebShaderBinding> GatheredTable = KeptTable;
			FString Why;
			const int32 NumGathered = GatherReadOnlyStorageBuffers(GatheredWgsl, GatheredTable, GatherDeclarations, GatherStorageBufferBudget, Why);
			if (NumGathered > 0)
			{
				FString Error;
				if (ValidateWgsl(GatheredWgsl, Error) != ETintResult::Translated)
				{
					Output.Errors.Add(FShaderCompilerError(*(TEXT("WebGPU: gathering read-only storage buffers: ") + Error)));
					if (Input.DumpDebugInfoEnabled())
					{
						FFileHelper::SaveStringToFile(GatheredWgsl, *FPaths::Combine(Input.DumpDebugInfoPath, TEXT("Rejected.wgsl")));
					}
					return false;
				}

				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("warning: WebGPU: %s|%s: %s"), *Input.VirtualSourceFilePath, *Input.EntryPointName, *Why)));
				Wgsl = MoveTemp(GatheredWgsl);
				KeptTable = MoveTemp(GatheredTable);
				for (const FWgslDeclaration& Declaration : ParseWgslDeclarations(Wgsl))
				{
					FWebShaderBinding* Entry = KeptTable.FindByPredicate([&Declaration](const FWebShaderBinding& B) { return B.Group == Declaration.Group && B.Binding == Declaration.Binding; });
					if (Entry && Entry->Kind == EWebBindingKind::StorageTexture)
					{
						const int32 FormatAt = Declaration.Type.Find(FString(UE::WebShaderCode::GetTexelFormatToken(Entry->StorageFormat)), ESearchCase::CaseSensitive, ESearchDir::FromStart, Declaration.Type.Find(TEXT("<")));
						Entry->StorageFormatOffset = uint32(Declaration.TypeOffset + FormatAt);
					}
				}
			}
			else if (NumGathered < 0)
			{
				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("WebGPU: %s|%s: %s"), *Input.VirtualSourceFilePath, *Input.EntryPointName, *Why)));
				return false;
			}
		}

		// WebGPU's default per-stage limits; devices may allow more, so these are warnings
		{
			const int32 NumStorageBuffers = KeptTable.FilterByPredicate([](const FWebShaderBinding& B) { return B.Kind == EWebBindingKind::StorageBuffer && !EnumHasAnyFlags(B.Flags, EWebBindingFlags::Gathered); }).Num();
			const int32 NumStorageTextures = KeptTable.FilterByPredicate([](const FWebShaderBinding& B) { return B.Kind == EWebBindingKind::StorageTexture; }).Num();
			const int32 NumSampledTextures = KeptTable.FilterByPredicate([](const FWebShaderBinding& B) { return B.Kind == EWebBindingKind::SampledTexture; }).Num();
			const int32 NumUsedSamplers = KeptTable.FilterByPredicate([](const FWebShaderBinding& B) { return B.Kind == EWebBindingKind::Sampler; }).Num();
			if (NumStorageBuffers > 8 || NumStorageTextures > 4 || NumSampledTextures > 16 || NumUsedSamplers > 16)
			{
				Output.Errors.Add(FShaderCompilerError(*FString::Printf(TEXT("warning: WebGPU limits: %s|%s: %d storage buffers (default limit 8), %d storage textures (4), %d sampled textures (16), %d samplers (16)"),
					*Input.VirtualSourceFilePath, *Input.EntryPointName, NumStorageBuffers, NumStorageTextures, NumSampledTextures, NumUsedSamplers)));
			}
		}

		for (FWebShaderBinding& Entry : KeptTable)
		{
			if (EnumHasAnyFlags(Entry.Flags, EWebBindingFlags::TypedBuffer))
			{
				const FString Constant = GetTypedBufferFormatConstant(Entry.TypedBufferSlot);
				const int32 At = Wgsl.Find(Constant, ESearchCase::CaseSensitive);
				Entry.StorageFormatOffset = At == INDEX_NONE ? UE::WebShaderCode::NoOffset : uint32(At + Constant.Len());
				Entry.StorageFormatLength = At == INDEX_NONE ? 0 : uint8(UE::WebShaderCode::TypedBufferFormatLiteralLength);
			}
		}

		TArray<uint8> ResourceTableBytes;
		{
			FMemoryWriter Ar(ResourceTableBytes);
			Ar << ResourceTable;
		}
		const FTCHARToUTF8 WgslUtf8(*Wgsl);
		if (WgslUtf8.Length() != Wgsl.Len())
		{
			Output.Errors.Add(FShaderCompilerError(TEXT("WebGPU: the WGSL is not ASCII, so its format token offsets would be wrong")));
			return false;
		}
		const FTCHARToUTF8 EntryPointUtf8(*Input.EntryPointName);
		FWebShaderCodeDesc Desc;
		Desc.Stage = GetStage(Frequency);
		Desc.WorkgroupSize[0] = WorkgroupSize[0];
		Desc.WorkgroupSize[1] = WorkgroupSize[1];
		Desc.WorkgroupSize[2] = WorkgroupSize[2];
		Desc.Bindings = KeptTable;
		Desc.Pairs = Pairs;
		Desc.VertexInputs = VertexInputs;
		Desc.StageInputs = StageInputs;
		Desc.StageOutputs = StageOutputs;
		Desc.EntryPoint = FAnsiStringView(EntryPointUtf8.Get(), EntryPointUtf8.Length());
		Desc.Code = FAnsiStringView(WgslUtf8.Get(), WgslUtf8.Length());
		Desc.ResourceTable = ResourceTableBytes;
		Output.ShaderCode.GetWriteAccess().Append(WriteWebShaderCode(Desc));

		FShaderCodePackedResourceCounts Counts = {};
		Counts.NumSamplers = uint8(NumSamplers);
		Counts.NumSRVs = uint8(NumSRVs);
		Counts.NumCBs = uint8(NumCBs);
		Counts.NumUAVs = uint8(NumUAVs);
		Output.ShaderCode.AddOptionalData(Counts);
		if (Input.Environment.CompilerFlags.Contains(CFLAG_ExtraShaderData))
		{
			Output.ShaderCode.AddOptionalData(FShaderCodeName::Key, TCHAR_TO_UTF8(*Input.GenerateShaderName()));
		}
		if (Input.DumpDebugInfoEnabled())
		{
			FFileHelper::SaveStringToFile(Wgsl, *FPaths::Combine(Input.DumpDebugInfoPath, TEXT("Final.wgsl")));
		}

		Output.Target = Input.Target;
		Output.SerializeShaderCodeValidation();
		Parser.ValidateShaderParameterTypes(Input, true, Output);
		Compiler.FlushErrors(Output.Errors);
		return Output.bSucceeded;
	}

	void CompileShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output)
	{
		Output.bSucceeded = CompileShaderInternal(Input, FString(PreprocessOutput.GetSourceViewWide()), Output);
	}

	void ModifyCompilerInput(FShaderCompilerInput& Input)
	{
		Input.Environment.SetDefine(TEXT("OVERRIDE_PLATFORMCOMMON_USH"), 1);
		Input.Environment.SetDefine(TEXT("COMPILER_HLSLCC"), 1);
		Input.Environment.SetDefine(TEXT("ES3_1_PROFILE"), 1);
		Input.Environment.SetDefine(TEXT("row_major"), TEXT(""));
		Input.Environment.SetDefine(TEXT("COMPILER_SUPPORTS_ATTRIBUTES"), 1);
		Input.Environment.SetDefine(TEXT("COMPILER_SUPPORTS_DUAL_SOURCE_BLENDING_SLOT_DECORATION"), 0);
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_ROV"), 0);
		Input.Environment.SetDefine(TEXT("PLATFORM_SUPPORTS_SM6_0_WAVE_OPERATIONS"), 0);
		// The stencil view of a depth-stencil texture returns the stencil in .x
		Input.Environment.SetDefine(TEXT("STENCIL_COMPONENT_SWIZZLE"), TEXT(".x"));
		if (Input.Environment.CompilerFlags.Contains(CFLAG_ForceFullFloatPrecision))
		{
			Input.Environment.SetDefine(TEXT("FORCE_FLOATS"), 1);
		}
	}

	bool RunSelfTest()
	{
		static const TCHAR* const Source = TEXT(R"(
[[vk::image_format("rgba8")]] RWTexture2D<float4> HintedOutput;
RWTexture2D<float4> DefaultOutput;
Texture2D<float4> InputTexture;
SamplerState InputSampler;
UE_UNFILTERABLE_SRV_HINT Texture2D<float4> DepthInput;
SamplerState DepthSampler;
Buffer<float4> TypedInput;
RWBuffer<uint> TypedCounter;
RWBuffer<float2> TypedOutput;

[numthreads(8, 8, 1)]
void MainCS(uint3 Id : SV_DispatchThreadID)
{
	uint Size;
	TypedCounter.GetDimensions(Size);
	uint Old;
	InterlockedAdd(TypedCounter[0], 1, Old);
	float4 Color = InputTexture.SampleLevel(InputSampler, float2(Id.xy) / 64.0, 0) + DepthInput.SampleLevel(DepthSampler, float2(Id.xy) / 64.0, 0) + TypedInput[Id.x] + float(Size + Old);
	HintedOutput[Id.xy] = Color;
	DefaultOutput[Id.xy] = Color;
	TypedOutput[Id.x] = Color.xy;
}
)");
		FShaderCompilerInput Input;
		Input.Target = FShaderTarget(SF_Compute, SP_NumPlatforms);
		Input.ShaderFormat = TEXT("SF_WEBGPU_MOBILE");
		Input.EntryPointName = TEXT("MainCS");
		Input.VirtualSourceFilePath = TEXT("/Platform/Wasm/WebGPUSelfTest.usf");
		FShaderCompilerOutput Output;
		TArray<FString> Failures;
		if (!CompileShaderInternal(Input, FString(Source), Output))
		{
			for (const FShaderCompilerError& Error : Output.Errors)
			{
				Failures.Add(Error.GetErrorString());
			}
			Failures.Add(TEXT("the fixture did not compile"));
		}
		else
		{
			FWebShaderCodeView View;
			if (!View.Parse(Output.ShaderCode.GetReadView()))
			{
				Failures.Add(TEXT("the container does not parse"));
			}
			else
			{
				int32 NumHinted = 0;
				int32 NumDefault = 0;
				int32 NumTyped = 0;
				TArray<FString> TypedFormats;
				for (const FWebShaderBinding& Binding : View.Bindings)
				{
					if (Binding.Kind == EWebBindingKind::StorageTexture)
					{
						const FAnsiStringView Token = View.Code.Mid(Binding.StorageFormatOffset, Binding.StorageFormatLength);
						if (Token != UE::WebShaderCode::GetTexelFormatToken(Binding.StorageFormat))
						{
							Failures.Add(FString::Printf(TEXT("storage texture %u: the token at its offset is '%s'"), Binding.Binding, *FString(Token)));
						}
						if (Binding.StorageFormatSource == EWebStorageFormatSource::Hinted)
						{
							++NumHinted;
							if (Binding.StorageFormat != EWebTexelFormat::Rgba8Unorm)
							{
								Failures.Add(TEXT("the hinted storage texture is not rgba8unorm"));
							}
						}
						else
						{
							++NumDefault;
						}
						if (Binding.Access != EWebStorageAccess::WriteOnly)
						{
							Failures.Add(TEXT("a storage texture the fixture only writes is not write-only"));
						}
					}
					if (EnumHasAnyFlags(Binding.Flags, EWebBindingFlags::TypedBuffer))
					{
						++NumTyped;
						const FAnsiStringView Literal = Binding.StorageFormatOffset == UE::WebShaderCode::NoOffset ? FAnsiStringView() : View.Code.Mid(Binding.StorageFormatOffset, Binding.StorageFormatLength);
						TypedFormats.Add(FString(Literal));
					}
				}
				if (NumHinted != 1 || NumDefault != 1)
				{
					Failures.Add(FString::Printf(TEXT("%d hinted and %d default storage textures, expected 1 and 1"), NumHinted, NumDefault));
				}
				// float4 read, uint atomics, float2 written: 4, 1 and 2 components of 32 bits
				TypedFormats.Sort();
				const TArray<FString> ExpectedFormats = { TEXT("0x00000012u"), TEXT("0x00000014u"), TEXT("0x00000071u") };
				if (NumTyped != 3 || TypedFormats != ExpectedFormats)
				{
					Failures.Add(FString::Printf(TEXT("%d typed buffers with format literals %s, expected 3 with %s"), NumTyped, *FString::Join(TypedFormats, TEXT(" ")), *FString::Join(ExpectedFormats, TEXT(" "))));
				}
				if (View.Pairs.Num() != 2)
				{
					Failures.Add(FString::Printf(TEXT("%d texture/sampler pairs, expected 2"), View.Pairs.Num()));
				}
				int32 NumUnfilterable = 0;
				for (const FWebTextureSamplerPair& Pair : View.Pairs)
				{
					const FWebShaderBinding& Texture = View.Bindings[Pair.Texture];
					const FWebShaderBinding& Sampler = View.Bindings[Pair.Sampler];
					if (Texture.SampleType == EWebTextureSampleType::UnfilterableFloat)
					{
						++NumUnfilterable;
						if (Texture.SampleClass != EWebSampleClass::Static || Sampler.SamplerType != EWebSamplerBindingType::NonFiltering || Sampler.SampleClass != EWebSampleClass::Static)
						{
							Failures.Add(TEXT("the unfilterable texture or its sampler is not static unfilterable-float and non-filtering"));
						}
					}
				}
				if (NumUnfilterable != 1)
				{
					Failures.Add(FString::Printf(TEXT("%d unfilterable sampled textures, expected 1"), NumUnfilterable));
				}
				if (View.Header->WorkgroupSize[0] != 8 || View.Header->WorkgroupSize[1] != 8)
				{
					Failures.Add(TEXT("wrong workgroup size"));
				}
			}
		}
		// Over the storage buffer budget with typed buffers only: some are read through gather heaps and keep their format slots
		{
			FString GatherSource;
			FString Sum = TEXT("0.0");
			for (int32 Index = 0; Index < GatherStorageBufferBudget + 2; ++Index)
			{
				GatherSource += FString::Printf(TEXT("Buffer<float> TypedInput%d;\n"), Index);
				Sum += FString::Printf(TEXT(" + TypedInput%d[Id.x]"), Index);
			}
			GatherSource += TEXT("RWBuffer<float> TypedSum;\n[numthreads(64, 1, 1)]\nvoid MainCS(uint3 Id : SV_DispatchThreadID)\n{\n\tTypedSum[Id.x] = ") + Sum + TEXT(";\n}\n");
			FShaderCompilerInput GatherInput;
			GatherInput.Target = FShaderTarget(SF_Compute, SP_NumPlatforms);
			GatherInput.ShaderFormat = TEXT("SF_WEBGPU_MOBILE");
			GatherInput.EntryPointName = TEXT("MainCS");
			GatherInput.VirtualSourceFilePath = TEXT("/Platform/Wasm/WebGPUSelfTestGather.usf");
			FShaderCompilerOutput GatherOutput;
			FWebShaderCodeView View;
			if (!CompileShaderInternal(GatherInput, GatherSource, GatherOutput) || !View.Parse(GatherOutput.ShaderCode.GetReadView()))
			{
				for (const FShaderCompilerError& Error : GatherOutput.Errors)
				{
					Failures.Add(Error.GetErrorString());
				}
				Failures.Add(TEXT("the typed gather fixture did not compile"));
			}
			else
			{
				int32 NumBound = 0;
				int32 NumGathered = 0;
				TSet<int32> FormatSlots;
				for (const FWebShaderBinding& Binding : View.Bindings)
				{
					if (Binding.Kind == EWebBindingKind::StorageBuffer && !EnumHasAnyFlags(Binding.Flags, EWebBindingFlags::Gathered))
					{
						++NumBound;
					}
					if (EnumHasAnyFlags(Binding.Flags, EWebBindingFlags::Gathered))
					{
						++NumGathered;
					}
					if (EnumHasAnyFlags(Binding.Flags, EWebBindingFlags::TypedBuffer))
					{
						FormatSlots.Add(Binding.TypedBufferSlot);
					}
				}
				if (NumGathered == 0 || NumBound > GatherStorageBufferBudget || FormatSlots.Num() != GatherStorageBufferBudget + 3)
				{
					Failures.Add(FString::Printf(TEXT("typed gather: %d gathered, %d storage buffers bound, %d distinct format slots"), NumGathered, NumBound, FormatSlots.Num()));
				}
			}
		}

		// Over the storage buffer budget with every read the right operand of a bitwise AND: the reads are still gathered
		{
			FString MaskSource;
			FString Masked = TEXT("Id.x");
			for (int32 Index = 0; Index < GatherStorageBufferBudget + 2; ++Index)
			{
				MaskSource += FString::Printf(TEXT("StructuredBuffer<uint> MaskInput%d;\n"), Index);
				Masked += FString::Printf(TEXT(" & MaskInput%d[Id.x]"), Index);
			}

			MaskSource += TEXT("RWStructuredBuffer<uint> MaskOutput;\n[numthreads(64, 1, 1)]\nvoid MainCS(uint3 Id : SV_DispatchThreadID)\n{\n\tMaskOutput[Id.x] = ") + Masked + TEXT(";\n}\n");
			FShaderCompilerInput MaskInput;
			MaskInput.Target = FShaderTarget(SF_Compute, SP_NumPlatforms);
			MaskInput.ShaderFormat = TEXT("SF_WEBGPU_MOBILE");
			MaskInput.EntryPointName = TEXT("MainCS");
			MaskInput.VirtualSourceFilePath = TEXT("/Platform/Wasm/WebGPUSelfTestGatherMask.usf");
			FShaderCompilerOutput MaskOutput;
			FWebShaderCodeView View;
			if (!CompileShaderInternal(MaskInput, MaskSource, MaskOutput) || !View.Parse(MaskOutput.ShaderCode.GetReadView()))
			{
				for (const FShaderCompilerError& Error : MaskOutput.Errors)
				{
					Failures.Add(Error.GetErrorString());
				}

				Failures.Add(TEXT("the masked gather fixture did not compile"));
			}
			else
			{
				int32 NumGathered = 0;
				for (const FWebShaderBinding& Binding : View.Bindings)
				{
					NumGathered += EnumHasAnyFlags(Binding.Flags, EWebBindingFlags::Gathered) ? 1 : 0;
				}

				if (NumGathered == 0)
				{
					Failures.Add(TEXT("masked gather: no read-only buffer gathered"));
				}
			}
		}

		// Over the storage buffer budget with writable buffers only: nothing can be gathered, so the stage fails to compile
		{
			FString WritableSource;
			FString Writes;
			for (int32 Index = 0; Index < GatherStorageBufferBudget + 2; ++Index)
			{
				WritableSource += FString::Printf(TEXT("RWStructuredBuffer<uint> WritableOutput%d;\n"), Index);
				Writes += FString::Printf(TEXT("\tWritableOutput%d[Id.x] = Id.x;\n"), Index);
			}

			WritableSource += TEXT("[numthreads(64, 1, 1)]\nvoid MainCS(uint3 Id : SV_DispatchThreadID)\n{\n") + Writes + TEXT("}\n");
			FShaderCompilerInput WritableInput;
			WritableInput.Target = FShaderTarget(SF_Compute, SP_NumPlatforms);
			WritableInput.ShaderFormat = TEXT("SF_WEBGPU_MOBILE");
			WritableInput.EntryPointName = TEXT("MainCS");
			WritableInput.VirtualSourceFilePath = TEXT("/Platform/Wasm/WebGPUSelfTestOverBudget.usf");
			FShaderCompilerOutput WritableOutput;
			const bool bWritableCompiled = CompileShaderInternal(WritableInput, WritableSource, WritableOutput);
			const bool bHasBudgetError = WritableOutput.Errors.ContainsByPredicate([](const FShaderCompilerError& Error) { return Error.GetErrorString().Contains(TEXT("storage buffers in one stage (budget")); });
			if (bWritableCompiled || !bHasBudgetError)
			{
				Failures.Add(TEXT("over budget: a stage above the storage buffer budget with nothing to gather compiled"));
			}
		}

		// A memory-only barrier on a non-uniform path is dropped; the one on the uniform path becomes a workgroup barrier
		{
			static const TCHAR* const BarrierSource = TEXT(R"(
RWStructuredBuffer<uint> BarrierSlots;
RWStructuredBuffer<uint> BarrierArrivals;
groupshared uint SharedValue;

[numthreads(64, 1, 1)]
void MainCS(uint3 Id : SV_DispatchThreadID, uint GroupIndex : SV_GroupIndex)
{
	if (GroupIndex == 0)
	{
		SharedValue = Id.x;
	}
	GroupMemoryBarrier();
	if (Id.x == 0)
	{
		BarrierSlots[0] = SharedValue;
		GroupMemoryBarrier();
		InterlockedAdd(BarrierArrivals[0], 1);
	}
}
)");
			FShaderCompilerInput BarrierInput;
			BarrierInput.Target = FShaderTarget(SF_Compute, SP_NumPlatforms);
			BarrierInput.ShaderFormat = TEXT("SF_WEBGPU_MOBILE");
			BarrierInput.EntryPointName = TEXT("MainCS");
			BarrierInput.VirtualSourceFilePath = TEXT("/Platform/Wasm/WebGPUSelfTestBarriers.usf");
			FShaderCompilerOutput BarrierOutput;
			FWebShaderCodeView View;
			if (!CompileShaderInternal(BarrierInput, BarrierSource, BarrierOutput) || !View.Parse(BarrierOutput.ShaderCode.GetReadView()))
			{
				for (const FShaderCompilerError& Error : BarrierOutput.Errors)
				{
					Failures.Add(Error.GetErrorString());
				}

				Failures.Add(TEXT("the barrier fixture did not compile"));
			}
			else
			{
				const FString Wgsl(View.Code);
				int32 NumBarriers = 0;
				for (int32 At = Wgsl.Find(TEXT("Barrier()")); At != INDEX_NONE; At = Wgsl.Find(TEXT("Barrier()"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1))
				{
					++NumBarriers;
				}

				const bool bHasDropWarning = BarrierOutput.Errors.ContainsByPredicate([](const FShaderCompilerError& Error) { return Error.GetErrorString().Contains(TEXT("WebGPU: 1 memory-only barrier")); });
				if (NumBarriers != 1 || !bHasDropWarning)
				{
					Failures.Add(FString::Printf(TEXT("barriers: %d in the WGSL, expected 1; drop warning %s"), NumBarriers, bHasDropWarning ? TEXT("present") : TEXT("missing")));
				}
			}

			// A control barrier from the source on a non-uniform path is never dropped: the shader still fails
			FString SyncSource = BarrierSource;
			const int32 NumReplaced = SyncSource.ReplaceInline(TEXT("\t\tGroupMemoryBarrier();"), TEXT("\t\tGroupMemoryBarrierWithGroupSync();"));
			FShaderCompilerOutput SyncOutput;
			const bool bSyncCompiled = CompileShaderInternal(BarrierInput, SyncSource, SyncOutput);
			const bool bHasUniformityError = SyncOutput.Errors.ContainsByPredicate([](const FShaderCompilerError& Error) { return Error.GetErrorString().Contains(TEXT("must only be called from uniform control flow")); });
			if (NumReplaced != 1 || bSyncCompiled || !bHasUniformityError)
			{
				Failures.Add(TEXT("barriers: a non-uniform source control barrier compiled"));
			}
		}


		// With the rgba32, rgba16 and r32 float image types taken, an unformatted float image (DXC infers none for float3) takes the rg32 placeholder
		{
			static const TCHAR* const PlaceholderSource = TEXT(R"(
[[vk::image_format("rgba32f")]] RWTexture2D<float4> OutputA;
[[vk::image_format("rgba16f")]] RWTexture2D<float4> OutputB;
[[vk::image_format("r32f")]] RWTexture2D<float4> OutputC;
RWTexture2D<float3> OutputD;

[numthreads(8, 8, 1)]
void MainCS(uint3 Id : SV_DispatchThreadID)
{
	OutputA[Id.xy] = 1.0;
	OutputB[Id.xy] = 2.0;
	OutputC[Id.xy] = 3.0;
	OutputD[Id.xy] = float3(4.0, 4.0, 4.0);
}
)");
			FShaderCompilerInput PlaceholderInput;
			PlaceholderInput.Target = FShaderTarget(SF_Compute, SP_NumPlatforms);
			PlaceholderInput.ShaderFormat = TEXT("SF_WEBGPU_MOBILE");
			PlaceholderInput.EntryPointName = TEXT("MainCS");
			PlaceholderInput.VirtualSourceFilePath = TEXT("/Platform/Wasm/WebGPUSelfTestPlaceholders.usf");
			FShaderCompilerOutput PlaceholderOutput;
			FWebShaderCodeView PlaceholderView;
			if (!CompileShaderInternal(PlaceholderInput, FString(PlaceholderSource), PlaceholderOutput))
			{
				for (const FShaderCompilerError& Error : PlaceholderOutput.Errors)
				{
					Failures.Add(Error.GetErrorString());
				}

				Failures.Add(TEXT("the placeholder fixture did not compile"));
			}
			else if (!PlaceholderView.Parse(PlaceholderOutput.ShaderCode.GetReadView()))
			{
				Failures.Add(TEXT("the placeholder container does not parse"));
			}
			else
			{
				int32 NumRg32 = 0;
				TArray<FString> Formats;
				for (const FWebShaderBinding& PlaceholderBinding : PlaceholderView.Bindings)
				{
					if (PlaceholderBinding.Kind == EWebBindingKind::StorageTexture)
					{
						NumRg32 += PlaceholderBinding.StorageFormat == EWebTexelFormat::Rg32Float ? 1 : 0;
						Formats.Add(FString(UE::WebShaderCode::GetTexelFormatToken(PlaceholderBinding.StorageFormat)));
					}
				}

				if (NumRg32 != 1)
				{
					Failures.Add(FString::Printf(TEXT("%d rg32float placeholders among %s, expected 1"), NumRg32, *FString::Join(Formats, TEXT(" "))));
				}
			}
		}

		if (Failures.Num() == 0)
		{
			UE_LOGF(LogTemp, Display, "WebGPU shader format self-test: PASS");
			return true;
		}
		UE_LOGF(LogTemp, Error, "WebGPU shader format self-test: FAIL\n%ls", *FString::Join(Failures, TEXT("\n")));
		return false;
	}
}
