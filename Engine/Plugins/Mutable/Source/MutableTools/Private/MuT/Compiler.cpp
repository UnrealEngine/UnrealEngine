// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuT/Compiler.h"

#include "MuT/AST.h"
#include "MuT/ASTOpParameter.h"
#include "MuT/ASTOpInstanceAdd.h"
#include "MuT/CodeGenerator.h"
#include "MuT/CodeOptimiser.h"
#include "MuT/CompilerPrivate.h"
#include "MuT/ErrorLog.h"
#include "MuT/ErrorLogPrivate.h"
#include "MuT/Node.h"
#include "MuT/NodePrivate.h"
#include "MuT/Table.h"
#include "MuR/Image.h"
#include "MuR/Mesh.h"
#include "MuR/Model.h"
#include "MuR/ModelPrivate.h"
#include "MuR/MutableTrace.h"
#include "MuR/Operations.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/Platform.h"
#include "MuR/Serialisation.h"
#include "MuR/MutableRuntimeModule.h"
#include "MuR/System.h"

#include "Trace/Detail/Channel.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformCrt.h"
#include "Hash/CityHash.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/AssertionMacros.h"
#include "Async/ParallelFor.h"

#include <inttypes.h>	// Required for 64-bit printf macros


namespace mu
{

    const char* CompilerOptions::GetTextureLayoutStrategyName( CompilerOptions::TextureLayoutStrategy s )
    {
        static const char* s_textureLayoutStrategyName[ 2 ] =
        {
            "Unscaled Pack",
            "No Packing",
        };

        return s_textureLayoutStrategyName[(int)s];
    }


	//---------------------------------------------------------------------------------------------
	FProxyFileContext::FProxyFileContext()
	{
		uint32 Seed = FPlatformTime::Cycles();
		FRandomStream RandomStream = FRandomStream((int32)Seed);
		CurrentFileIndex = RandomStream.GetUnsignedInt();
	}


    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    CompilerOptions::CompilerOptions()
    {
        m_pD = new Private();
    }


    //---------------------------------------------------------------------------------------------
    CompilerOptions::~CompilerOptions()
    {
        check( m_pD );
        delete m_pD;
        m_pD = 0;
    }


    //---------------------------------------------------------------------------------------------
    CompilerOptions::Private* CompilerOptions::GetPrivate() const
    {
        return m_pD;
    }


    //---------------------------------------------------------------------------------------------
    void CompilerOptions::SetLogEnabled( bool bEnabled)
    {
        m_pD->bLog = bEnabled;
    }


    //---------------------------------------------------------------------------------------------
    void CompilerOptions::SetOptimisationEnabled( bool bEnabled)
    {
        m_pD->OptimisationOptions.bEnabled = bEnabled;
        if (bEnabled)
        {
            m_pD->OptimisationOptions.bConstReduction = true;
        }
    }


    //---------------------------------------------------------------------------------------------
    void CompilerOptions::SetConstReductionEnabled( bool bConstReductionEnabled )
    {
        m_pD->OptimisationOptions.bConstReduction = bConstReductionEnabled;
    }


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetUseDiskCache(bool bEnabled)
	{
		m_pD->OptimisationOptions.DiskCacheContext = bEnabled ? &m_pD->DiskCacheContext : nullptr;
	}


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetUseConcurrency(bool bEnabled)
	{
		m_pD->bUseConcurrency = bEnabled;
	}


    //---------------------------------------------------------------------------------------------
    void CompilerOptions::SetOptimisationMaxIteration( int32 maxIterations )
    {
        m_pD->OptimisationOptions.MaxOptimisationLoopCount = maxIterations;
    }


    //---------------------------------------------------------------------------------------------
    void CompilerOptions::SetIgnoreStates( bool bIgnore )
    {
        m_pD->bIgnoreStates = bIgnore;
    }


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetImageCompressionQuality(int32 Quality)
	{
		m_pD->ImageCompressionQuality = Quality;
	}


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetImageTiling(int32 Tiling)
	{
		m_pD->ImageTiling = Tiling;
	}


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetDataPackingStrategy(int32 MinTextureResidentMipCount, uint64 EmbeddedDataBytesLimit, uint64 PackagedDataBytesLimit)
	{
		m_pD->EmbeddedDataBytesLimit = EmbeddedDataBytesLimit;
		m_pD->PackagedDataBytesLimit = PackagedDataBytesLimit;
		m_pD->MinTextureResidentMipCount = MinTextureResidentMipCount;
	}


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetEnableProgressiveImages(bool bEnabled)
	{
		m_pD->OptimisationOptions.bEnableProgressiveImages = bEnabled;
	}


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetImagePixelFormatOverride(const FImageOperator::FImagePixelFormatFunc& InFunc)
	{
		m_pD->ImageFormatFunc = InFunc;
	}


	//---------------------------------------------------------------------------------------------
	void CompilerOptions::SetReferencedResourceCallback(const FReferencedResourceFunc& Provider)
	{
		m_pD->OptimisationOptions.ReferencedResourceProvider = Provider;
	}

    void CompilerOptions::SetDisableImageGeneration(bool bDisabled)
    {
		m_pD->OptimisationOptions.bDisableImageGeneration = bDisabled;
    }

    void CompilerOptions::SetDisableMeshGeneration(bool bDisabled)
    {
		m_pD->OptimisationOptions.bDisableMeshGeneration = bDisabled;
    }

	void CompilerOptions::LogStats() const
	{
		UE_LOG(LogMutableCore, Log, TEXT("   Cache Files Written : %" PRIu64), m_pD->DiskCacheContext.FilesWritten.load());
		UE_LOG(LogMutableCore, Log, TEXT("   Cache Files Read    : %" PRIu64), m_pD->DiskCacheContext.FilesRead.load());
		UE_LOG(LogMutableCore, Log, TEXT("   Cache MB Written    : %" PRIu64), m_pD->DiskCacheContext.BytesWritten.load() >> 20);
		UE_LOG(LogMutableCore, Log, TEXT("   Cache MB Read       : %" PRIu64), m_pD->DiskCacheContext.BytesRead.load()>>20);
	}
	
	
	//---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    Compiler::Compiler( Ptr<CompilerOptions> options )
    {
        m_pD = new Private();
        m_pD->Options = options;
        if (!m_pD->Options)
        {
            m_pD->Options = new CompilerOptions;
        }
    }


    //---------------------------------------------------------------------------------------------
    Compiler::~Compiler()
    {
        check( m_pD );
        delete m_pD;
        m_pD = 0;
    }

    namespace Private
    {
        void RemoveDisabledAddInstanceOpsValues(const Ptr<CompilerOptions>& Options, const TArray<FStateCompilationData>& States)
        {
            MUTABLE_CPUPROFILER_SCOPE(RemoveDisabledAddInstanceOpsValues);
            
            TArray<Ptr<ASTOp>> Roots;
            for(const FStateCompilationData& State : States)
            {
                Roots.Add(State.root);
            }

            TArray<Ptr<ASTOpInstanceAdd>> InstanceAddOpsToRemove;

            const bool bRemoveMeshes = Options->GetPrivate()->OptimisationOptions.bDisableMeshGeneration;
            const bool bRemoveImages = Options->GetPrivate()->OptimisationOptions.bDisableImageGeneration;

            // Gather all InstanceAddOps its value needs to be removed.
            if (bRemoveMeshes || bRemoveImages)
            {
                ASTOp::Traverse_TopDown_Unique_Imprecise(Roots, [&](Ptr<ASTOp> Node)
                //ASTOp::Traverse_TopRandom_Unique_NonReentrant(Roots, [&](Ptr<ASTOp> Node)
                {
			        
                    bool bProcessChildren = GetOpDataType(Node->GetOpType()) == DT_INSTANCE;
                    if (!bProcessChildren)
                    {
                        return false;
                    }

                    switch (Node->GetOpType())
                    {

                    case EOpType::IN_ADDMESH:
                    {
                        Ptr<ASTOpInstanceAdd> TypedNode = static_cast<ASTOpInstanceAdd*>(Node.get());
                        if (bRemoveMeshes && TypedNode)
                        {
                            InstanceAddOpsToRemove.Add(TypedNode);
                        }
                        break;
                    }
                    case EOpType::IN_ADDIMAGE:
                    {
                        Ptr<ASTOpInstanceAdd> TypedNode = static_cast<ASTOpInstanceAdd*>(Node.get());
                        if (bRemoveImages && TypedNode)
                        {
                            InstanceAddOpsToRemove.Add(TypedNode);
                        }
                        break;
                    }

                    default:
                        break;
                    }

                    return true;
                });
            }

            // Remove the ops dangling from the InstanceAddOp but keep the InstanceAddOp for simplicity and parity with a full AST.
            // The case of missing value is contemplated in all usages.
            for (Ptr<ASTOpInstanceAdd>& InstanceAddOp : InstanceAddOpsToRemove)
            {
                InstanceAddOp->value = nullptr;
            }
        }
    }

    //---------------------------------------------------------------------------------------------
	TSharedPtr<FModel> Compiler::Compile( const Ptr<Node>& pNode )
    {
        MUTABLE_CPUPROFILER_SCOPE(Compile);

        TArray< FStateCompilationData > states;
        Ptr<ErrorLog> genErrorLog;
		TArray<FParameterDesc> Parameters;
        {
            CodeGenerator gen( m_pD->Options->GetPrivate() );

            gen.GenerateRoot( pNode );

            check( !gen.States.IsEmpty() );

            for ( const TPair<FObjectState, Ptr<ASTOp>>& s: gen.States )
            {
                FStateCompilationData data;
                data.nodeState = s.Key;
                data.root = s.Value;
                data.state.Name = s.Key.Name;
                states.Add( data );
            }

            genErrorLog = gen.ErrorLog;

			// Set the parameter list from the non-optimized data, so that we have them all even if they are optimized out
			int32 ParameterCount = gen.FirstPass.ParameterNodes.Num();
			Parameters.SetNum(ParameterCount);
			int32 ParameterIndex = 0;
			for ( const TPair<Ptr<const Node>, Ptr<ASTOpParameter>>& Entry : gen.FirstPass.ParameterNodes )
			{
				Parameters[ParameterIndex] = Entry.Value->parameter;
				++ParameterIndex;
			}

			// Sort the parameters as deterministically as possible.
			struct FParameterSortPredicate
			{
				bool operator()(const FParameterDesc& A, const FParameterDesc& B) const
				{
					if (A.Name < B.Name) return true;
					if (A.Name > B.Name) return false;
					return A.UID < B.UID;
				}
			};
			
			FParameterSortPredicate SortPredicate;
			Parameters.Sort(SortPredicate);
		}

        mu::Private::RemoveDisabledAddInstanceOpsValues(m_pD->Options, states);

        // Slow AST code verification for debugging.
        //TArray<Ptr<ASTOp>> roots;
        //for( const FStateCompilationData& s: states)
        //{
        //    roots.Add(s.root);
        //}
        //ASTOp::FullAssert(roots);

        // Optimize the generated code
        {
            CodeOptimiser optimiser( m_pD->Options, states );
            optimiser.OptimiseAST( );
        }

        // Link the Program and generate state data.
		TSharedPtr<FModel> pResult = MakeShared<FModel>();
        FProgram& Program = pResult->GetPrivate()->Program;

		check(Program.Parameters.IsEmpty());
		Program.Parameters = Parameters;

		// Preallocate ample memory
		Program.ByteCode.Reserve(16 * 1024 * 1024);
		Program.OpAddress.Reserve(1024 * 1024);

		// Keep the link options outside the scope because it is also used to cache constant data that has already been 
		// added and could be reused across states.
		FImageOperator ImOp = FImageOperator::GetDefault(m_pD->Options->GetPrivate()->ImageFormatFunc);
		FLinkerOptions LinkerOptions(ImOp);

		for(FStateCompilationData& s: states )
        {
			LinkerOptions.MinTextureResidentMipCount = m_pD->Options->GetPrivate()->MinTextureResidentMipCount;

            if (s.root)
            {
				s.state.Root = ASTOp::FullLink(s.root, Program, &LinkerOptions);
            }
            else
            {
                s.state.Root = 0;
            }
        }

		Program.ByteCode.Shrink();
		Program.OpAddress.Shrink();

        // Set the runtime parameter indices.
        for(FStateCompilationData& s: states )
        {
            for ( int32 RuntimeParameterIndex=0; RuntimeParameterIndex <s.nodeState.RuntimeParams.Num(); ++RuntimeParameterIndex)
            {
                int32 paramIndex = -1;
                for ( int32 i=0; paramIndex<0 && i<Program.Parameters.Num(); ++i )
                {
                    if ( Program.Parameters[i].Name
                         ==
                         s.nodeState.RuntimeParams[RuntimeParameterIndex] )
                    {
                        paramIndex = (int)i;
                    }
                }

                if (paramIndex>=0)
                {
                    s.state.m_runtimeParameters.Add( paramIndex );
                }
                else
                {
					FString Temp = FString::Printf(TEXT(
						"The state [%s] refers to a parameter [%s]  that has not been found in the model. This error can be "
						"safely dismissed in case of partial compilation."), 
						*s.nodeState.Name,
						*s.nodeState.RuntimeParams[RuntimeParameterIndex]);
                    m_pD->ErrorLog->GetPrivate()->Add(Temp, ELMT_WARNING, pNode->GetMessageContext() );
                }
            }

            // Generate the mask of update cache ops
            for ( const auto& a: s.m_updateCache )
            {
                s.state.m_updateCache.Emplace(a->linkedAddress);
            }

            // Sort the update cache addresses for performance and determinism
            s.state.m_updateCache.Sort();

            // Generate the mask of dynamic resources
            for ( const auto& a: s.m_dynamicResources )
            {
                uint64 relevantMask = 0;
                for ( const auto& b: a.Value )
                {
                    // Find the index in the model parameter list
                    int paramIndex = -1;
                    for ( int32 i=0; paramIndex<0 && i<Program.Parameters.Num(); ++i )
                    {
                        if ( Program.Parameters[i].Name == b )
                        {
                            paramIndex = (int)i;
                        }
                    }
                    check(paramIndex>=0);

                    // Find the position in the state data vector.
                    int32 IndexInRuntimeList = s.state.m_runtimeParameters.Find( paramIndex );

                    if (IndexInRuntimeList !=INDEX_NONE )
                    {
                        relevantMask |= uint64(1) << IndexInRuntimeList;
                    }
                }

                // TODO: this shouldn't happen but it seems to happen. Investigate.
                // Maybe something with the difference of precision between the relevant parameters
                // in operation subtrees.
                //check(relevantMask!=0);
                if (relevantMask!=0)
                {
                    s.state.m_dynamicResources.Emplace( a.Key->linkedAddress, relevantMask );
                }
            }            

            // Sort for performance and determinism
            s.state.m_dynamicResources.Sort();

            Program.States.Add(s.state);
        }

		UE_LOG(LogMutableCore, Verbose, TEXT("(int) %s : %ld"), TEXT("Program size"), int64(Program.OpAddress.Num()));

        // Merge the log in the right order
        genErrorLog->Merge( m_pD->ErrorLog.get() );
        m_pD->ErrorLog = genErrorLog.get();

		// Pack data
		m_pD->GenerateRoms(pResult.Get(), LinkerOptions.AdditionalData );

		UE_LOG(LogMutableCore, Verbose, TEXT("(int) %s : %ld"), TEXT("Program size"), int64(Program.OpAddress.Num()));

		// We are not touching the program anymore. Ensure we are not wasting memory.
		Program.Roms.Shrink();
		Program.ConstantImageLODsPermanent.Shrink();
		Program.ConstantImageLODIndices.Shrink();
		Program.ConstantImages.Shrink();
		Program.ConstantMeshesPermanent.Shrink();
		Program.ConstantStrings.Shrink();
		Program.ConstantSkeletons.Shrink();
		Program.ConstantPhysicsBodies.Shrink();
		Program.Parameters.Shrink();

        return pResult;
    }


    //---------------------------------------------------------------------------------------------
    ErrorLogPtrConst Compiler::GetLog() const
    {
        return m_pD->ErrorLog;
    }


	//---------------------------------------------------------------------------------------------
	namespace
	{
		inline void EnsureUniqueRomId(TSet<uint32>& UsedIds, uint32& RomId)
		{
			while (true)
			{
				bool bAlreadyUsed = false;
				UsedIds.FindOrAdd( RomId, &bAlreadyUsed);

				if (!bAlreadyUsed)
				{
					break;
				}

				// Generate a new Id. It is not going to be stable accross build, which means it may hurt content patching
				// a little bit, but it shouldn't happen often.
				RomId++;
			}
		}
	}


	//---------------------------------------------------------------------------------------------
	void Compiler::Private::GenerateRoms(FModel* Model, const FLinkerOptions::FAdditionalData& AdditionalData )
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(GenerateRoms);

		uint64 EmbeddedDataBytesLimit = Options->GetPrivate()->EmbeddedDataBytesLimit;

		mu::FProgram& Program = Model->GetPrivate()->Program;

		// These are used for logging only.
		int32 NumRoms = 0;
		uint64 NumRomsBytes = 0;
		int32 NumEmbedded = 0;
		int32 NumEmbeddedBytes = 0;
		int32 NumHighRes = 0;
		uint64 NumHighResBytes = 0;

		// Maximum number of roms
		int32 MaxRomCount = Program.ConstantImageLODsPermanent.Num() + Program.ConstantMeshesPermanent.Num();
		Program.Roms.Reserve(MaxRomCount);

		TSet<uint32> UsedIds;
		UsedIds.Reserve(MaxRomCount);

		TArray<FRomData> RomDatas;
		RomDatas.SetNumZeroed(FMath::Max(Program.ConstantImageLODsPermanent.Num(), Program.ConstantMeshesPermanent.Num()));

		// Images
		{
			MUTABLE_CPUPROFILER_SCOPE(GenerateRoms_ImageIds);

			TArray<TSharedPtr<const FImage>> AllMips = MoveTemp(Program.ConstantImageLODsPermanent);
			Program.ConstantImageLODsPermanent = {};
			Program.ConstantImageLODsPermanent.Reserve(AllMips.Num());


			ParallelFor(AllMips.Num(),
				[EmbeddedDataBytesLimit, &Program, &AllMips, &RomDatas](uint32 MipIndex)
				{
					TSharedPtr<const FImage>& Resource = AllMips[MipIndex];

					// Serialize to find out final size of this rom
					FOutputSizeStream SizeStream;
					FOutputArchive MemoryArch(&SizeStream);
					FImage::Serialise(Resource.Get(), MemoryArch);


					FRomData& RomData = RomDatas[MipIndex];
					RomData.ResourceType = DT_IMAGE;
					RomData.Size = SizeStream.GetBufferSize();

					// If the resource uses less memory than the threshold, don't save it in a separate rom.
					if (RomData.Size <= EmbeddedDataBytesLimit)
					{
						return;
					}

					// RomData.ResourceIndex will be filled below when we split in permanent and streamable
					// RomData.Flags will be filled below

					uint64 FullHash = CityHash64(reinterpret_cast<const char*>(Resource->GetLODData(0)), Resource->GetLODDataSize(0));
					RomData.Id = GetTypeHash(FullHash);
				});

			// Generate the high-res flags for images
			{
				// Initially all are high-res because if at least one reference to a mip is not we will set it to not-high-res
				TArray<bool> IsLODHighRes;
				IsLODHighRes.Init(true, AllMips.Num());

				for (int32 ImageIndex = 0; ImageIndex < Program.ConstantImages.Num(); ++ImageIndex)
				{
					const FImageLODRange& LODRange = Program.ConstantImages[ImageIndex];

					int32 NumHighResMips = FMath::Max(0, AdditionalData.SourceImagePerConstant[ImageIndex].SourceHighResMips);

					for (int32 LODRangeIndex = NumHighResMips; LODRangeIndex < LODRange.LODCount; ++LODRangeIndex)
					{
						FConstantResourceIndex LODIndex = Program.ConstantImageLODIndices[LODRange.FirstIndex + LODRangeIndex];
						check(!LODIndex.Streamable); // Not classified yet
						IsLODHighRes[LODIndex.Index] = false;
					}

					// Moreover, at least one mip of each image has to be non-highres
					if (LODRange.LODCount > 0)
					{
						FConstantResourceIndex LastLODIndex = Program.ConstantImageLODIndices[LODRange.FirstIndex + LODRange.LODCount - 1];
						check(!LastLODIndex.Streamable); // Not classified yet
						IsLODHighRes[LastLODIndex.Index] = false;
					}
				}

				for (int32 MipIndex = 0; MipIndex < AllMips.Num(); ++MipIndex)
				{
					// If this mip represents a high-quality mip, flag the rom as such
					if (IsLODHighRes[MipIndex])
					{
						FRomData& RomData = RomDatas[MipIndex];
						EnumAddFlags(RomData.Flags, ERomFlags::HighRes);

						++NumHighRes;
						NumHighResBytes += RomData.Size;
					}
				}
			}

			{
				MUTABLE_CPUPROFILER_SCOPE(GenerateRoms_ImageSourceIds);

				for (int32 ImageIndex = 0; ImageIndex < Program.ConstantImages.Num(); ++ImageIndex)
				{
					const FImageLODRange& LODRange = Program.ConstantImages[ImageIndex];

					uint32 SourceId = AdditionalData.SourceImagePerConstant[ImageIndex].SourceId;

					for (int32 LODRangeIndex = 0; LODRangeIndex < LODRange.LODCount; ++LODRangeIndex)
					{
						FConstantResourceIndex ResourceIndex = Program.ConstantImageLODIndices[LODRange.FirstIndex + LODRangeIndex];
						check(!ResourceIndex.Streamable); // Not classified yet
						RomDatas[ResourceIndex.Index].SourceId = SourceId;
					}
				}
			}

			// Split the data in permanent and streamable and assign final FConstantResourceIndex
			{
				MUTABLE_CPUPROFILER_SCOPE(GenerateRoms_ImageSplit);

				TArray<FConstantResourceIndex> IndexPerMip;
				IndexPerMip.SetNumUninitialized(AllMips.Num());

				for (int32 MipIndex = 0; MipIndex < AllMips.Num(); ++MipIndex)
				{
					FRomData& RomData = RomDatas[MipIndex];
					if (RomData.Size > EmbeddedDataBytesLimit)
					{
						NumRoms++;
						NumRomsBytes += RomData.Size;

						// Ensure that the Id is unique
						EnsureUniqueRomId(UsedIds, RomData.Id);

						uint32 RomIndex = Program.Roms.Num();
						check(RomIndex < 0x7fffffff);

						IndexPerMip[MipIndex] = {RomIndex, 1};
						Program.ConstantImageLODsStreamed.Add(RomIndex, AllMips[MipIndex]);

						Program.Roms.Add(RomData);
					}
					else
					{
						uint32 Index = uint32(Program.ConstantImageLODsPermanent.Num());
						check(Index < 0x7fffffff);
						IndexPerMip[MipIndex] = { Index, 0 };
						Program.ConstantImageLODsPermanent.Add(AllMips[MipIndex]);

						NumEmbedded++;
						NumEmbeddedBytes += RomData.Size;
					}
				}

				for (int32 Index = 0; Index < Program.ConstantImageLODIndices.Num(); ++Index)
				{
					int32 RomDataIndex = Program.ConstantImageLODIndices[Index].Index;
					Program.ConstantImageLODIndices[Index] = IndexPerMip[RomDataIndex];
				}
			}
		}

		// Meshes
		TArray<TSharedPtr<const FMesh>> AllMeshes = MoveTemp(Program.ConstantMeshesPermanent);
		Program.ConstantMeshesPermanent = {};
		Program.ConstantMeshesPermanent.Reserve(AllMeshes.Num());

		// Meshes indices will be remapped as they are classified between streamed and permanent
		TArray<uint32> OldToNewMeshIndex;
		OldToNewMeshIndex.SetNumUninitialized(AllMeshes.Num());

		FMemory::Memzero( RomDatas.GetData(), RomDatas.GetAllocatedSize() );
		{
			MUTABLE_CPUPROFILER_SCOPE(GenerateRoms_MeshIds);

			ParallelFor(AllMeshes.Num(),
				[EmbeddedDataBytesLimit, &AllMeshes , &Program, &RomDatas](uint32 ResourceIndex)
				{
					TSharedPtr<const FMesh>& ResData = AllMeshes[ResourceIndex];

					// Serialize to memory, to find out final size of this rom
					const FMesh* Resource = ResData.Get();
					int32 ApproximateSize = Resource->GetDataSize();

					FOutputMemoryStream MemStream(ApproximateSize + 64 * 1024);
					FOutputArchive MemoryArch(&MemStream);
					FMesh::Serialise(ResData.Get(), MemoryArch);

					FRomData& RomData = RomDatas[ResourceIndex];
					RomData.ResourceType = DT_MESH;
					RomData.Size = MemStream.GetBufferSize();

					// If the resource uses less memory than the threshold, don't save it in a separate rom.
					if (RomData.Size <= EmbeddedDataBytesLimit)
					{
						return;
					}

					// RomData.ResourceIndex will be filled below when we split in permanent and streamable
					// RomData.Flags will be filled below

					// Ensure that the Id is unique
					uint64 FullHash = CityHash64(reinterpret_cast<const char*>(MemStream.GetBuffer()), MemStream.GetBufferSize());
					RomData.Id = GetTypeHash(FullHash);
				});
		}

		// Split the data in permanent and streamable and assign final FConstantResourceIndex
		{
			MUTABLE_CPUPROFILER_SCOPE(GenerateRoms_MeshSplit);

			for (int32 MeshIndex = 0; MeshIndex < AllMeshes.Num(); ++MeshIndex)
			{
				FRomData& RomData = RomDatas[MeshIndex];
				RomData.SourceId = AdditionalData.SourceMeshPerConstant[MeshIndex].SourceId;

				FConstantResourceIndex ResourceIndex;

				if (RomData.Size > EmbeddedDataBytesLimit)
				{
					NumRoms++;
					NumRomsBytes += RomData.Size;

					// Ensure that the Id is unique
					EnsureUniqueRomId(UsedIds, RomData.Id);

					uint32 RomIndex = Program.Roms.Num();
					check(RomIndex < 0x7fffffff);

					ResourceIndex = { RomIndex, 1 };
					Program.ConstantMeshesStreamed.Add(RomIndex, AllMeshes[MeshIndex]);

					Program.Roms.Add(RomData);
				}
				else
				{
					uint32 Index = uint32(Program.ConstantMeshesPermanent.Num());
					check(Index < 0x7fffffff);
					ResourceIndex = { Index, 0 };
					Program.ConstantMeshesPermanent.Add(AllMeshes[MeshIndex]);

					NumEmbedded++;
					NumEmbeddedBytes += RomData.Size;
				}

				OldToNewMeshIndex[MeshIndex] = *reinterpret_cast<const uint32*>(&ResourceIndex);
			}
		}

		// Remap mesh constant references in bytecode
		for (int32 OpIndex=0; OpIndex<Program.OpAddress.Num(); ++OpIndex)
		{
			EOpType Type = Program.GetOpType(OpIndex);
			if (Type == EOpType::ME_CONSTANT)
			{
				OP::ResourceConstantArgs Args = Program.GetOpArgs<OP::ResourceConstantArgs>(OpIndex);
				Args.value = OldToNewMeshIndex[Args.value];
				Program.SetOpArgs<OP::ResourceConstantArgs>(OpIndex, Args);
			}
		}

		UE_LOG(LogMutableCore, Log, TEXT("Generated roms: %d (%d KB) are embedded, %d (%d KB) are streamed of which %d (%d KB) are high-res."), 
			NumEmbedded, uint32(NumEmbeddedBytes/1024), NumRoms, uint32(NumRomsBytes/1024), NumHighRes, uint32(NumHighResBytes/1024));
	}


}

