// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuR/Model.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMath.h"
#include "Misc/AssertionMacros.h"
#include "MuR/Image.h"
#include "MuR/Mesh.h"
#include "MuR/Model.h"
#include "MuR/Operations.h"
#include "MuR/Parameters.h"
#include "MuR/Serialisation.h"
#include "MuR/Serialisation.h"
#include "MuR/Types.h"
#include "Templates/Tuple.h"

class UTexture;
class USkeletalMesh;
class UMaterialInterface;


namespace UE::Mutable::Private
{
	MUTABLE_IMPLEMENT_POD_SERIALISABLE(FRomDataRuntime);
	MUTABLE_IMPLEMENT_POD_SERIALISABLE(FRomDataCompile);
	MUTABLE_IMPLEMENT_POD_SERIALISABLE(FImageLODRange);
	MUTABLE_IMPLEMENT_POD_SERIALISABLE(FMeshContentRange);
	MUTABLE_IMPLEMENT_POD_SERIALISABLE(FConstantResourceIndex);

	
	FProgram::FProgram()
	{
		// Add the null instruction at address 0.
		// TODO: Will do it in the linker
		AppendCode( ByteCode, EOpType::NONE );
		OpAddress.Add(0);
	}


	void FProgram::FState::Serialise(FOutputArchive& Arch) const
	{
		Arch << Name;
		Arch << Root;
		Arch << m_runtimeParameters;
		Arch << m_updateCache;
		Arch << m_dynamicResources;
	}


	void FProgram::FState::Unserialise(FInputArchive& Arch)
	{
		Arch >> Name;
		Arch >> Root;
		Arch >> m_runtimeParameters;
		Arch >> m_updateCache;
		Arch >> m_dynamicResources;
	}


	uint64 FProgram::FState::IsDynamic(OP::ADDRESS At) const
	{
		uint64 Result = 0;

		for (int32 Index = 0; Index < m_dynamicResources.Num(); ++Index)
		{
			if (m_dynamicResources[Index].Key == At)
			{
				Result = m_dynamicResources[Index].Value;
				break;
			}
		}

		return Result;
	}


	bool FProgram::FState::IsUpdateCache(OP::ADDRESS At) const
	{
		bool Result = false;

		for (int32 i = 0; !Result && i < m_updateCache.Num(); ++i)
		{
			if (m_updateCache[i] == At)
			{
				Result = true;
			}
		}

		return Result;
	}


	void FProgram::FState::AddUpdateCache(OP::ADDRESS At)
	{
		if (!IsUpdateCache(At))
		{
			m_updateCache.Add(At);
		}
	}


	void FProgram::Serialise(FOutputArchive& Arch) const
	{
		Arch << OpAddress;
		Arch << ByteCode;
		Arch << States;
		Arch << Roms;
		Arch << RomsCompileData;
		Arch << ConstantImageLODsPermanent;
		Arch << ConstantImageLODIndices;
		Arch << ConstantImages;
		Arch << ConstantMeshesPermanent;
		Arch << ConstantMeshContentIndices;
		Arch << ConstantMeshes;
		Arch << ConstantExtensionData;
		Arch << ConstantStrings;
		Arch << ConstantUInt32Lists;
		Arch << ConstantUInt64Lists;
		Arch << ConstantLayouts;
		Arch << ConstantProjectors;
		Arch << ConstantMatrices;
		Arch << ConstantShapes;
		Arch << ConstantCurves;
		Arch << ConstantSkeletons;
		Arch << Parameters;
		Arch << Ranges;
		Arch << ParameterLists;
		Arch << RelevantParameterList;
		Arch << ConstantMaterials;
		Arch << ConstantNames;
	}


	void FProgram::Unserialise(FInputArchive& Arch)
	{
		Arch >> OpAddress;
		Arch >> ByteCode;
		Arch >> States;
		Arch >> Roms;
		Arch >> RomsCompileData;
		Arch >> ConstantImageLODsPermanent;
		Arch >> ConstantImageLODIndices;
		Arch >> ConstantImages;
		Arch >> ConstantMeshesPermanent;
		Arch >> ConstantMeshContentIndices;
		Arch >> ConstantMeshes;
		Arch >> ConstantExtensionData;
		Arch >> ConstantStrings;
		Arch >> ConstantUInt32Lists;
		Arch >> ConstantUInt64Lists;
		Arch >> ConstantLayouts;
		Arch >> ConstantProjectors;
		Arch >> ConstantMatrices;
		Arch >> ConstantShapes;
		Arch >> ConstantCurves;
		Arch >> ConstantSkeletons;
		Arch >> Parameters;
		Arch >> Ranges;
		Arch >> ParameterLists;
		Arch >> RelevantParameterList;
		Arch >> ConstantMaterials;
		Arch >> ConstantNames;
		
		PendingOpsPerRom.SetNum(Roms.Num());
		RomWeights.SetNumZeroed(Roms.Num());

		PostLoad();
	}
	
	void FProgram::PostLoad()
	{
		// Convert Skeletons' BoneIds to FNames for runtime operations
		const int32 NumSkeletons = ConstantSkeletons.Num();
		for (int32 Index = 0; Index < NumSkeletons; ++Index)
		{
			TManagedPtr<FSkeleton> Skeleton = ConstCastManagedPtr<FSkeleton>(ConstantSkeletons[Index]);

			const TArray<uint32>& BoneIds = Skeleton->BoneIds;

			TArray<FName>& BoneNames = Skeleton->BoneNames;
			BoneNames.Reset(BoneIds.Num());

			for (uint32 BoneId : BoneIds)
			{
				BoneNames.Add(ConstantNames[BoneId]);
			}
		}
	}

	void FProgram::LogHistogram() const
    {
#if 0
        uint64 countPerType[(int32)EOpType::COUNT];
        mutable_memset(countPerType,0,sizeof(countPerType));

        for ( const uint32& o: OpAddress )
        {
            EOpType type = GetOpType(o);
            countPerType[(int32)type]++;
        }

		TArray< TPair<uint64,EOpType> > sorted((int32)EOpType::COUNT);
        for (int32 i=0; i<(int32)EOpType::COUNT; ++i)
        {
            sorted[i].second = (EOpType)i;
            sorted[i].first = countPerType[i];
        }

        std::sort(sorted.begin(),sorted.end(), []( const pair<uint64,EOpType>& a, const pair<uint64,EOpType>& b )
        {
            return a.first>b.first;
        });

        UE_LOG(LogMutableCore,Log, TEXT("Op histogram (%llu ops):"), OpAddress.Num());
        for(int32 i=0; i<8; ++i)
        {
            float p = sorted[i].first/float(OpAddress.Num())*100.0f;
            UE_LOG(LogMutableCore,Log, TEXT("  %3.2f%% : %d"), p, (int32)sorted[i].second );
        }
#endif
    }


    void FProgram::UnloadRoms() const
    {
    	for (int32 RomIndex = 0; RomIndex < Roms.Num(); ++RomIndex)
    	{
    		UnloadRom(RomIndex);
    	}
    }


    void FProgram::UnloadRom(int32 RomIndex, int32* OutDataSize) const
    {
	    if (DebugRom && (DebugRomAll||RomIndex == DebugRomIndex))
		    UE_LOG(LogMutableCore, Log, TEXT("Unloading rom %d."), RomIndex);

	    if (LoadedMemTrackedRoms.IsValidIndex(RomIndex))
	    {
		    LoadedMemTrackedRoms.RemoveAt(RomIndex);
	    }

	    switch (Roms[RomIndex].ResourceType)
	    {
	    case uint32(ERomDataType::Image):
		    {
			    TManagedPtr<const FImage> Data;
			    ConstantImageLODsStreamed.RemoveAndCopyValue(RomIndex, Data);
			    if (OutDataSize && Data)
			    {
				    *OutDataSize = Data->GetDataSize();
			    }
			    break;
		    }
	    case uint32(ERomDataType::Mesh):
		    {
			    TManagedPtr<const FMesh> Data;
			    ConstantMeshesStreamed.RemoveAndCopyValue(RomIndex, Data);
			    if (OutDataSize && Data)
			    {
				    *OutDataSize = Data->GetDataSize();
			    }
			    break;
		    }
	    //TODO(Max): Make materials loadable and unloadable from a rom
	    default:
		    check(false);
		    break;
	    }
    }


    int32 FProgram::GetRomBytes(int32 RomIndex) const
    {
	    int32 Result = 0;
	    switch (Roms[RomIndex].ResourceType)
	    {
	    case uint32(ERomDataType::Image):
		    {
			    const TManagedPtr<const FImage>* Data = ConstantImageLODsStreamed.Find(RomIndex);
			    if (Data)
			    {
				    Result = (*Data)->GetDataSize();
			    }
			    break;
		    }
	    case uint32(ERomDataType::Mesh):
		    {
			    const TManagedPtr<const FMesh>* Data = ConstantMeshesStreamed.Find(RomIndex);
			    if (Data)
			    {
				    Result = (*Data)->GetDataSize();
			    }
			    break;
		    }
	    //TODO(Max): Make materials loadable and unloadable from a rom
	    default:
		    check(false);
		    break;
	    }

	    return Result;
    }


    void FProgram::SetMeshRomValue(uint32 RomIndex, const TManagedPtr<FMesh>& Value) const
    {
	    check(Roms[RomIndex].ResourceType == uint32(ERomDataType::Mesh));
	    check(!ConstantMeshesStreamed.Contains(RomIndex));

	    LoadedMemTrackedRoms.EmplaceAt(RomIndex, (uint8)Roms[RomIndex].ResourceType);
	    ConstantMeshesStreamed.Add(RomIndex, Value);
    }


    void FProgram::SetImageRomValue(uint32 RomIndex, const TManagedPtr<FImage>& Value) const
    {
	    check(Roms[RomIndex].ResourceType == uint32(ERomDataType::Image));
	    check(!ConstantImageLODsStreamed.Contains(RomIndex));

	    LoadedMemTrackedRoms.EmplaceAt(RomIndex, (uint8)Roms[RomIndex].ResourceType);
	    ConstantImageLODsStreamed.Add(RomIndex, Value);
    }


    OP::CONSTANT_EXTENSIONDATA_INDEX FProgram::AddConstant(const TManagedPtr<const FExtensionData>& Data)
    {
	    // Ensure unique
	    for (int32 Index = 0; Index < ConstantExtensionData.Num(); Index++)
	    {
		    const FExtensionData* Candidate = ConstantExtensionData[Index].Data.Get();
		    if (*Candidate == *Data)
		    {
			    return Index;
		    }
	    }

	    FExtensionDataConstant& NewConstant = ConstantExtensionData.AddDefaulted_GetRef();
	    NewConstant.Data = Data;

	    return ConstantExtensionData.Num() - 1;
    }


    OP::ADDRESS FProgram::AddConstant(const TManagedPtr<const FLayout>& Layout)
    {
	    // Ensure unique
	    for (int32 Index = 0; Index < ConstantLayouts.Num(); ++Index)
	    {
		    if (ConstantLayouts[Index] == Layout)
		    {
			    return (OP::ADDRESS)Index;
		    }
	    }

	    OP::ADDRESS Index = OP::ADDRESS(ConstantLayouts.Num());
	    ConstantLayouts.Add(Layout);
	    return Index;
    }


	OP::ADDRESS FProgram::AddConstant(const TManagedPtr<const FSkeleton>& InSkeleton)
	{
		// Ensure unique
		for (int32 i = 0; i < ConstantSkeletons.Num(); ++i)
		{
			if (ConstantSkeletons[i] == InSkeleton
				||
				*ConstantSkeletons[i] == *InSkeleton // Does not compare BoneIds
				)
			{
				return (OP::ADDRESS)i;
			}
		}

		// Convert FNames to FBoneIds
		TManagedPtr<FSkeleton> Skeleton = InSkeleton->Clone();

		const TArray<FName>& BoneNames = Skeleton->BoneNames;
		const int32 NumBoneNames = BoneNames.Num();

		TArray<uint32>& BoneIds = Skeleton->BoneIds;
		BoneIds.SetNumUninitialized(NumBoneNames);

		for (int32 Index = 0; Index < NumBoneNames; ++Index)
		{
			BoneIds[Index] = AddConstant(BoneNames[Index]);
		}

		return OP::ADDRESS(ConstantSkeletons.Add(Skeleton));
	}


    OP::ADDRESS FProgram::AddConstant(const TManagedPtr<const FPhysicsBody>& PhysicsBody)
    {
	    // Ensure unique
	    for (int32 Index = 0; Index < ConstantPhysicsBodies.Num(); ++Index)
	    {
		    if (ConstantPhysicsBodies[Index] == PhysicsBody || *ConstantPhysicsBodies[Index] == *PhysicsBody )
		    {
			    return (OP::ADDRESS)Index;
		    }
	    }

	    OP::ADDRESS index = OP::ADDRESS(ConstantPhysicsBodies.Num());
	    ConstantPhysicsBodies.Add(PhysicsBody);
	    return index;
    }


    OP::CONSTANT_STRING_INDEX FProgram::AddConstant(const FString& Str)
    {     
	    return (OP::CONSTANT_STRING_INDEX)ConstantStrings.AddUnique(Str);
    }


	uint32 FProgram::AddConstant(const FName& InName)
	{
		const FString NameString = InName.ToString().ToLower();
		uint32 NameId = CityHash32(reinterpret_cast<const char*>(*NameString), NameString.Len() * sizeof(FString::ElementType));

		FName& ConstantName = ConstantNames.FindOrAdd(NameId, InName);
		while (ConstantName != InName)
		{
			// Increase Id in an attempt to make it unique again.
			++NameId;
			ConstantName = ConstantNames.FindOrAdd(NameId, InName);
		}

		return NameId;
	}


	OP::ADDRESS FProgram::AddConstant(const TArray<FName>& NameList)
	{
		const int32 NumNames = NameList.Num();

		TArray<uint32> NameAddrs;
		NameAddrs.SetNumUninitialized(NumNames);

		for (int32 NameIndex = 0; NameIndex < NumNames; ++NameIndex)
		{
			NameAddrs[NameIndex] = AddConstant(NameList[NameIndex]);
		}

		return (OP::ADDRESS)AddConstant(NameAddrs);
	}


    OP::ADDRESS FProgram::AddConstant(const TArray<uint32>& UInt32List)
    {
	    return (OP::ADDRESS)ConstantUInt32Lists.AddUnique(UInt32List);
    }


    OP::ADDRESS FProgram::AddConstant(const TArray<uint64>& UInt64List)
    {
	    return (OP::ADDRESS)ConstantUInt64Lists.AddUnique(UInt64List);
    }


    OP::ADDRESS FProgram::AddConstant(const TArray<FString>& StringList)
    {
	    const int32 NumStrings = StringList.Num();

	    TArray<uint32> StringAddrs;
	    StringAddrs.SetNum(NumStrings);

	    for (int32 StringIndex = 0; StringIndex < NumStrings; ++StringIndex)
	    {
		    StringAddrs[StringIndex] = AddConstant(StringList[StringIndex]);
	    }

	    return (OP::ADDRESS)AddConstant(StringAddrs);
    }


    OP::CONSTANT_MATRIX_INDEX FProgram::AddConstant(const FMatrix44f& Constant)
    {
	    // Ensure unique
	    for (int32 i = 0; i < ConstantMatrices.Num(); ++i)
	    {
		    if (ConstantMatrices[i] == Constant)
		    {
			    return (OP::CONSTANT_MATRIX_INDEX)i;
		    }
	    }

	    OP::CONSTANT_MATRIX_INDEX Index = OP::CONSTANT_MATRIX_INDEX(ConstantMatrices.Num());
	    ConstantMatrices.Add(Constant);
	    return Index;
    }


    OP::CONSTANT_SHAPE_INDEX FProgram::AddConstant(const FShape& Constant)
    {
	    // Ensure unique
	    for (int32 Index = 0; Index<ConstantShapes.Num(); ++Index)
	    {
		    if (ConstantShapes[Index] == Constant)
		    {
			    return (OP::CONSTANT_SHAPE_INDEX)Index;
		    }
	    }

	    OP::CONSTANT_SHAPE_INDEX Index = OP::CONSTANT_SHAPE_INDEX(ConstantShapes.Num());
	    ConstantShapes.Add(Constant);
	    return Index;
    }


    OP::ADDRESS FProgram::AddConstant(const FProjector& Constant)
    {
	    // Ensure unique
	    for (int32 Index = 0; Index < ConstantProjectors.Num(); ++Index)
	    {
		    if (ConstantProjectors[Index] == Constant)
		    {
			    return (OP::ADDRESS)Index;
		    }
	    }

	    OP::ADDRESS Index = OP::ADDRESS(ConstantProjectors.Num());
	    ConstantProjectors.Add(Constant);
	    return Index;
    }


    OP::ADDRESS FProgram::AddConstant(const FRichCurve& Constant)
    {
	    OP::ADDRESS Index = OP::ADDRESS(ConstantCurves.AddUnique(Constant ));
	    return Index;
    }


    OP::ADDRESS FProgram::AddConstant(const TManagedPtr<const FMaterial>& Material)
    {
	    for (int32 Index=0; Index<ConstantMaterials.Num(); ++Index)
	    {
		    if (ConstantMaterials[Index] == Material || *ConstantMaterials[Index] == *Material)
		    {
			    return static_cast<OP::ADDRESS>(Index);
		    }
	    }

	    OP::ADDRESS Index = static_cast<OP::ADDRESS>(ConstantMaterials.Num());
	    ConstantMaterials.Add(Material);
	    return Index;
    }


    TManagedPtr<const FImage> FProgram::GetImageLOD(FConstantResourceIndex Index) const
    {
	    TManagedPtr<const FImage> Mip;
	    if (!Index.Streamable)
	    {
		    if (ConstantImageLODsPermanent.IsValidIndex(Index.Index))
		    {
			    Mip = ConstantImageLODsPermanent[Index.Index];
		    }
	    }
	    else
	    {
		    const TManagedPtr<const FImage>* Found = ConstantImageLODsStreamed.Find(Index.Index);
		    if (Found)
		    {
			    Mip = *Found;
		    }
	    }

	    return Mip;
    }


    void FProgram::GetExtensionDataConstant(int32 ConstantIndex, TManagedPtr<const FExtensionData>& Result) const
    {
	    const FExtensionDataConstant& Constant = ConstantExtensionData[ConstantIndex];

	    check(Constant.Data);

	    Result = Constant.Data;
    }


    EOpType FProgram::GetOpType(OP::ADDRESS At) const
    {
	    if (At >= OP::ADDRESS(OpAddress.Num()))
	    {
		    return EOpType::NONE;
	    }
		
	    EOpType Result;
	    uint64 byteCodeAddress = OpAddress[At];
	    FMemory::Memcpy(&Result, &ByteCode[byteCodeAddress], sizeof(EOpType));
	    check(Result < EOpType::COUNT);
	    return Result;
    }


    const uint8* FProgram::GetOpArgsPointer(OP::ADDRESS At) const
    {
	    uint64 byteCodeAddress = OpAddress[At];
	    byteCodeAddress += sizeof(EOpType);
	    const uint8* pData = (const uint8*)&ByteCode[byteCodeAddress];
	    return pData;
    }


    uint8* FProgram::GetOpArgsPointer(OP::ADDRESS At)
    {
	    uint64 byteCodeAddress = OpAddress[At];
	    byteCodeAddress += sizeof(EOpType);
	    uint8* pData = (uint8*)&ByteCode[byteCodeAddress];
	    return pData;
    }


    void FProgram::MarkRomUsed(int32 RomIndex) const
    {
	    RomWeights[RomIndex].Key++;
	    RomWeights[RomIndex].Value = ++FSystem::RomTick;
    }


    void FModel::Serialise(const FModel* Model, FOutputArchive& Arch)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

        Arch << *Model;
    }

   
    class FOutputModelStream : public FOutputStream
    {
    public:

        // Life cycle
        FOutputModelStream(FModelWriter* InStreamer)
            : Streamer(InStreamer)
        {
        }

        // FInputStream interface
        void Write(const void* Data, uint64 Size) override
        {
            Streamer->Write(Data, Size);
        }

    private:
        FModelWriter* Streamer;
    };


    void FModel::Serialise(FModel* Model, FModelWriter& Streamer, bool bDropData)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		UE::Mutable::Private::FProgram& Program = Model->Program;

		FOutputMemoryStream MemStream(16 * 1024 * 1024);

		// Save images and unload from memory
		for (TPair<uint32, TManagedPtr<const FImage>>& Entry: Program.ConstantImageLODsStreamed )
		{
			int32 RomIndex = Entry.Key;
			const FRomDataRuntime& RomData = Program.Roms[RomIndex];
			check(RomData.ResourceType == uint32(ERomDataType::Image));

			// Serialize to memory, to find out final size of this rom
			MemStream.Reset();
			FOutputArchive MemoryArch(&MemStream);
			FImage::Serialise(Entry.Value.Get(), MemoryArch);
			check(RomData.Size == MemStream.GetBufferSize());

			Streamer.OpenWriteFile(RomIndex, true);
			Streamer.Write(MemStream.GetBuffer(), MemStream.GetBufferSize());
			Streamer.CloseWriteFile();

			// Do this progressively to avoid duplicating all data in memory.
			if (bDropData)
			{
				Entry.Value.Reset();
			}
		}

		if (bDropData)
		{
			Program.ConstantImageLODsStreamed.Empty(0);
		}

		// Save meshes and unload from memory
		for (TPair<uint32, TManagedPtr<const FMesh>>& ResData : Program.ConstantMeshesStreamed)
		{
			int32 RomIndex = ResData.Key;
			const FRomDataRuntime& RomData = Program.Roms[RomIndex];
			check(RomData.ResourceType == uint32(ERomDataType::Mesh));

			// Serialize to memory, to find out final size of this rom
			MemStream.Reset();
			FOutputArchive MemoryArch(&MemStream);
			FMesh::Serialise(ResData.Value.Get(), MemoryArch);
			check(RomData.Size == MemStream.GetBufferSize());

			Streamer.OpenWriteFile(RomIndex, true);
			Streamer.Write(MemStream.GetBuffer(), MemStream.GetBufferSize());
			Streamer.CloseWriteFile();

			// Do this progressively to avoid duplicating all data in memory.
			if (bDropData)
			{
				ResData.Value.Reset();
			}
		}

		if (bDropData)
		{
			Program.ConstantMeshesStreamed.Empty(0);
		}

		// Store the main data of the model
		{
			Streamer.OpenWriteFile(0, false);
			FOutputModelStream stream(&Streamer);
			FOutputArchive arch(&stream);

			arch << *Model;

			Streamer.CloseWriteFile();
		}
	}


	bool FModel::HasExternalData() const
    {
		return Program.Roms.Num() > 0;
    }

	
#if WITH_EDITOR
	bool FModel::IsValid() const
	{
		return Program.bIsValid;
	}


	void FModel::Invalidate()
    {
		Program.bIsValid = false;
    }
#endif


	void FModel::UnloadExternalData()
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		Program.ConstantImageLODsStreamed.Empty(0);
		Program.ConstantMeshesStreamed.Empty(0);
	}


	TSharedPtr<FModel> FModel::StaticUnserialise(FInputArchive& Arch)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		TSharedPtr<FModel> pResult = MakeShared<FModel>();
        Arch >> *pResult;
        return pResult;
    }


	void FModel::Serialise(FOutputArchive& Arch) const
	{
		Arch << Program;
	}


	void FModel::Unserialise(FInputArchive& Arch)
	{
		Arch >> Program;
	}


	bool FModel::GetBoolDefaultValue(int32 Index) const
    {
    	check(Program.Parameters.IsValidIndex(Index));
		check(Program.Parameters[Index].Type == EParameterType::Bool);

        // Early out in case of invalid parameters
        if (!Program.Parameters.IsValidIndex(Index) ||
            Program.Parameters[Index].Type != EParameterType::Bool)
        {
            return false;
        }
		
        return Program.Parameters[Index].DefaultValue.Get<FParamBoolType>();
    }


	int32 FModel::GetIntDefaultValue(int32 Index) const
	{
		check(Program.Parameters.IsValidIndex(Index));
		check(Program.Parameters[Index].Type == EParameterType::Int);

        // Early out in case of invalid parameters
        if (!Program.Parameters.IsValidIndex(Index) ||
            Program.Parameters[Index].Type != EParameterType::Int)
        {
            return 0;
        }
		
        return Program.Parameters[Index].DefaultValue.Get<FParamIntType>();
	}


	float FModel::GetFloatDefaultValue(int32 Index) const
	{
    	check(Program.Parameters.IsValidIndex(Index));
		check(Program.Parameters[Index].Type == EParameterType::Float);

        // Early out in case of invalid parameters
        if (!Program.Parameters.IsValidIndex(Index) ||
            Program.Parameters[Index].Type != EParameterType::Float)
        {
            return 0.0f;
        }
		
        return Program.Parameters[Index].DefaultValue.Get<FParamFloatType>();
	}


	void FModel::GetColourDefaultValue(int32 Index, FVector4f& OutValue) const
    {
    	check(Program.Parameters.IsValidIndex(Index));
		check(Program.Parameters[Index].Type == EParameterType::Color);

        // Early out in case of invalid parameters
        if (!Program.Parameters.IsValidIndex(Index) ||
            Program.Parameters[Index].Type != EParameterType::Color)
        {
            return;
        }

        const FParamColorType& Color = Program.Parameters[Index].DefaultValue.Get<FParamColorType>();
		
		OutValue = Color;
    }


	FMatrix44f FModel::GetMatrixDefaultValue(int32 Index) const
	{
    	check(Program.Parameters.IsValidIndex(Index));
    	check(Program.Parameters[Index].Type == EParameterType::Matrix);

    	// Early out in case of invalid parameters
    	if (!Program.Parameters.IsValidIndex(Index) ||
			Program.Parameters[Index].Type != EParameterType::Matrix)
    	{
    		return FMatrix44f::Identity;
    	}

    	return Program.Parameters[Index].DefaultValue.Get<FParamMatrixType>();
	}


	void FModel::GetProjectorDefaultValue(int32 Index, EProjectorType* OutProjectionType, FVector3f* OutPos,
	                                     FVector3f* OutDir, FVector3f* OutUp, FVector3f* OutScale, float* OutProjectionAngle) const
	{
    	check(Program.Parameters.IsValidIndex(Index));
		check(Program.Parameters[Index].Type == EParameterType::Projector);

        // Early out in case of invalid parameters
        if (!Program.Parameters.IsValidIndex(Index) ||
            Program.Parameters[Index].Type != EParameterType::Projector)
        {
            return;
        }

        const FProjector& Projector = Program.Parameters[Index].DefaultValue.Get<FParamProjectorType>();
        if (OutProjectionType) *OutProjectionType = Projector.type;
    	if (OutPos) *OutPos = Projector.position;
		if (OutDir) *OutDir = Projector.direction;
    	if (OutUp) *OutUp = Projector.up;
    	if (OutScale) *OutScale = Projector.scale;
    	if (OutProjectionAngle) *OutProjectionAngle = Projector.projectionAngle;
	}

	
    int32 FProgram::GetRomCount() const
    {
    	return Roms.Num();
    }

	
#if WITH_EDITOR
	uint32 FProgram::GetRomSourceId(int32 Index) const
	{
		return RomsCompileData[Index].SourceId;
	}
#endif

	
    uint32 FProgram::GetRomSize(int32 Index) const
    {
    	return Roms[Index].Size;
    }


    bool FProgram::IsRomLoaded(int32 RomIndex) const
    {
	    switch (Roms[RomIndex].ResourceType)
	    {
	    case uint32(ERomDataType::Image):
		    return ConstantImageLODsStreamed.Contains(RomIndex);
	    case uint32(ERomDataType::Mesh):
		    return ConstantMeshesStreamed.Contains(RomIndex);
	    //TODO(Max): Make materials loadable and unloadable from a rom
	    default:
		    check(false);
		    break;
	    }

	    return false;
    }


    ERomDataType FProgram::GetRomDataType(int32 Index) const
	{
		return static_cast<ERomDataType>(Roms[Index].ResourceType);
	}

	
	bool FProgram::IsRomHighRes(int32 Index) const
	{
		return Roms[Index].IsHighRes == 1;
	}

	
    int32 FProgram::GetConstantImageRomId(int32 ConstantImageIndex, int32 LODIndex) const
    {
        check(ConstantImages.IsValidIndex(ConstantImageIndex));
        
        FImageLODRange LODRange = ConstantImages[ConstantImageIndex];

        if (LODIndex >= LODRange.LODCount) 
        {
            return -1; 
        }

        FConstantResourceIndex ResourceIndex = ConstantImageLODIndices[LODRange.FirstIndex + LODIndex];
        if (!ResourceIndex.Streamable)
        {
            return -1;
        }

        return ResourceIndex.Index;
    }


	TSharedPtr<FParameters> FModel::NewParameters(TSharedPtr<const FModel> Model, const FParameters* OldParameters)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

        TSharedPtr<FParameters> pRes = MakeShared<FParameters>();

        pRes->Model = Model;

		const FProgram& Program = Model->Program;
        pRes->Values.SetNum(Program.Parameters.Num());
        for ( int32 p=0; p< Program.Parameters.Num(); ++p )
        {
            pRes->Values[p] = Program.Parameters[p].DefaultValue;
        }

        // Copy old values
        if ( OldParameters )
        {
            for ( int32 p=0; p<OldParameters->GetCount(); ++p )
            {
                int32 thisP = pRes->Find( OldParameters->GetName(p) );

                if ( thisP>=0 )
                {
                    if ( OldParameters->GetType(p)==pRes->GetType(thisP) )
                    {
                        switch ( pRes->GetType(thisP) )
                        {
						case EParameterType::Bool:
                            pRes->SetBoolValue( thisP, OldParameters->GetBoolValue(p) );
                            break;

                        case EParameterType::Int:
                            pRes->SetIntValue( thisP, OldParameters->GetIntValue(p) );
                            break;

                        case EParameterType::Float:
                            pRes->SetFloatValue( thisP, OldParameters->GetFloatValue(p) );
                            break;

                        case EParameterType::Color:
                        {
                            FVector4f V;
                            OldParameters->GetColourValue( p, V );
                            pRes->SetColourValue( thisP, V );
                            break;
                        }

                        case EParameterType::Projector:
                        {
//							float m[16];
//							Parameters->GetProjectorValue( p, m );
                            pRes->Values[thisP].Set<FParamProjectorType>(OldParameters->Values[p].Get<FParamProjectorType>());
                            break;
                        }

                        case EParameterType::Texture:
                            pRes->SetTextureValue(thisP, OldParameters->GetTextureValue(p));
                            break;
                        	
                        case EParameterType::SkeletalMesh:
                        	pRes->SetSkeletalMeshValue(thisP, OldParameters->GetSkeletalMeshValue(p));
                        	break;
                        	
	        			case EParameterType::Material:
	        				pRes->SetMaterialValue(thisP, OldParameters->GetMaterialValue(p));
	        				break;
                        	
	        			case EParameterType::InstancedStruct:
	        				pRes->SetInstancedStructValue(thisP, OldParameters->GetInstancedStructValue(p));
	        				break;

                        default:
                            check(false);
                            break;
                        }
                    }
                }
            }
        }

        return pRes;
    }


    bool FModel::IsParameterMultidimensional(const int32 ParamIndex) const
    {
		if (Program.Parameters.IsValidIndex(ParamIndex))
		{
			return Program.Parameters[ParamIndex].Ranges.Num() > 0;
		}

		return false;
    }
	

    int32 FModel::GetStateCount() const
    {
        return (int32)Program.States.Num();
    }


    const FString& FModel::GetStateName( int32 index ) const
    {
        const char* strRes = 0;

        if ( index>=0 && index<(int32)Program.States.Num() )
        {
            return Program.States[index].Name;
        }

		static FString None;
        return None;
    }


    int32 FModel::FindState( const FString& Name ) const
    {
        int32 res = -1;

        for ( int32 i=0; res<0 && i<(int32)Program.States.Num(); ++i )
        {
            if ( Program.States[i].Name == Name )
            {
                res = i;
            }
        }

        return res;
    }


    int32 FModel::GetStateParameterCount( int32 stateIndex ) const
    {
        int32 res = -1;

        if ( stateIndex>=0 && stateIndex<(int32)Program.States.Num() )
        {
            res = (int32)Program.States[stateIndex].m_runtimeParameters.Num();
        }

        return res;
    }


    int32 FModel::GetStateParameterIndex( int32 stateIndex, int32 paramIndex ) const
    {
        int32 res = -1;

        if ( stateIndex>=0 && stateIndex<(int32)Program.States.Num() )
        {
            const FProgram::FState& state = Program.States[stateIndex];
            if ( paramIndex>=0 && paramIndex<(int32)state.m_runtimeParameters.Num() )
            {
                res = (int32)state.m_runtimeParameters[paramIndex];
            }
        }

        return res;
    }
}

