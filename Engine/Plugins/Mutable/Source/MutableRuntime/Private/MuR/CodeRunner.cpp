// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/CodeRunner.h"

#include "OpMeshTransformWithMesh.h"
#include "GenericPlatform/GenericPlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathSSE.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/AssertionMacros.h"
#include "MuR/ImagePrivate.h"
#include "MuR/Instance.h"
#include "MuR/InstancePrivate.h"
#include "MuR/Mesh.h"
#include "MuR/MeshBufferSet.h"
#include "MuR/Model.h"
#include "MuR/ModelPrivate.h"
#include "MuR/MutableMath.h"
#include "MuR/MutableString.h"
#include "MuR/MutableTrace.h"
#include "MuR/OpImageApplyComposite.h"
#include "MuR/OpImageBinarise.h"
#include "MuR/OpImageBlend.h"
#include "MuR/OpImageColourMap.h"
#include "MuR/OpImageDisplace.h"
#include "MuR/OpImageGradient.h"
#include "MuR/OpImageInterpolate.h"
#include "MuR/OpImageInvert.h"
#include "MuR/OpImageLuminance.h"
#include "MuR/OpImageNormalCombine.h"
#include "MuR/OpImageProject.h"
#include "MuR/OpImageRasterMesh.h"
#include "MuR/OpImageSaturate.h"
#include "MuR/OpImageTransform.h"
#include "MuR/OpLayoutPack.h"
#include "MuR/OpLayoutRemoveBlocks.h"
#include "MuR/OpMeshApplyLayout.h"
#include "MuR/OpMeshApplyPose.h"
#include "MuR/OpMeshBind.h"
#include "MuR/OpMeshClipDeform.h"
#include "MuR/OpMeshClipMorphPlane.h"
#include "MuR/OpMeshClipWithMesh.h"
#include "MuR/OpMeshDifference.h"
#include "MuR/OpMeshExtractLayoutBlock.h"
#include "MuR/OpMeshFormat.h"
#include "MuR/OpMeshGeometryOperation.h"
#include "MuR/OpMeshMerge.h"
#include "MuR/OpMeshMorph.h"
#include "MuR/OpMeshRemove.h"
#include "MuR/OpMeshReshape.h"
#include "MuR/OpMeshTransform.h"
#include "MuR/OpMeshOptimizeSkinning.h"
#include "MuR/Operations.h"
#include "MuR/Parameters.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/PhysicsBody.h"
#include "MuR/Platform.h"
#include "MuR/Skeleton.h"
#include "MuR/SystemPrivate.h"
#include "Templates/Tuple.h"
#include "Trace/Detail/Channel.h"

namespace
{

int32 ForcedProjectionMode = -1;
static FAutoConsoleVariableRef CVarForceProjectionSamplingMode (
	TEXT("mutable.ForceProjectionMode"),
	ForcedProjectionMode,
	TEXT("force mutable to use an specific projection mode, 0 = Point + None, 1 = Bilinear + TotalAreaHeuristic, -1 uses the values provided by the projector."),
	ECVF_Default);

float GlobalProjectionLodBias = 0.0f;
static FAutoConsoleVariableRef CVarGlobalProjectionLodBias (
	TEXT("mutable.GlobalProjectionLodBias"),
	GlobalProjectionLodBias,
	TEXT("Lod bias applied to the lod resulting form the best mip computation for ImageProject operations, only used if a min filter method different than None is used."),
	ECVF_Default);

bool bUseProjectionVectorImpl = true;
static FAutoConsoleVariableRef CVarUseProjectionVectorImpl (
	TEXT("mutable.UseProjectionVectorImpl"),
	bUseProjectionVectorImpl,
	TEXT("If set to true, enables the vectorized implementation of the projection pixel processing."),
	ECVF_Default);

float GlobalImageTransformLodBias = 0.0f;
static FAutoConsoleVariableRef CVarGlobalImageTransformLodBias (
	TEXT("mutable.GlobalImageTransformLodBias"),
	GlobalImageTransformLodBias,
		TEXT("Lod bias applied to the lod resulting form the best mip computation for ImageTransform operations"),
	ECVF_Default);

bool bUseImageTransformVectorImpl = true;
static FAutoConsoleVariableRef CVarUseImageTransformVectorImpl (
	TEXT("mutable.UseImageTransformVectorImpl"),
	bUseImageTransformVectorImpl,
	TEXT("If set to true, enables the vectorized implementation of the image transform pixel processing."),
	ECVF_Default);
}

namespace mu
{

	TSharedRef<CodeRunner> CodeRunner::Create(
		const FSettings& InSettings,
		class FSystem::Private* InSystem,
		EExecutionStrategy InExecutionStrategy,
		const TSharedPtr<const FModel>& InModel,
		const FParameters* InParams,
		OP::ADDRESS At,
		uint32 InLODMask, uint8 ExecutionOptions, int32 InImageLOD, FScheduledOp::EType Type)
	{
		return MakeShared<CodeRunner>(FPrivateToken {},
				InSettings, InSystem, InExecutionStrategy, InModel, InParams, At, InLODMask, ExecutionOptions, InImageLOD, Type);
	}

    CodeRunner::CodeRunner(FPrivateToken PrivateToken, 
		const FSettings& InSettings,
		class FSystem::Private* InSystem,
		EExecutionStrategy InExecutionStrategy,
		const TSharedPtr<const FModel>& InModel,
		const FParameters* InParams,
		OP::ADDRESS at,
		uint32 InLodMask, uint8 executionOptions, int32 InImageLOD, FScheduledOp::EType Type )
		: Settings(InSettings)
		, RunnerCompletionEvent(TEXT("CodeRunnerCompletioneEventInit"))
		, ExecutionStrategy(InExecutionStrategy)
		, System(InSystem)
		, Model(InModel)
		, Params(InParams)
		, LODMask(InLodMask)
	{
		const FProgram& program = Model->GetPrivate()->Program;
		ScheduledStagePerOp.resize(program.OpAddress.Num());

		// We will read this in the end, so make sure we keep it.
   		if (Type == FScheduledOp::EType::Full)
   		{
			GetMemory().IncreaseHitCount(FCacheAddress(at, 0, executionOptions));
		}
    
		// Start with a completed Event. This is checked at StartRun() to make sure StartRun is not called while there is 
		// a Run in progress.
		RunnerCompletionEvent.Trigger();

		ImageLOD = InImageLOD;
	
		// Push the root operation
		FScheduledOp rootOp;
		rootOp.At = at;
		rootOp.ExecutionOptions = executionOptions;
		rootOp.Type = Type;
		AddOp(rootOp);
	}


    //---------------------------------------------------------------------------------------------
	FProgramCache& CodeRunner::GetMemory()
    {
		return *System->WorkingMemoryManager.CurrentInstanceCache;
	}


	TTuple<UE::Tasks::FTask, TFunction<void()>> CodeRunner::LoadExternalImageAsync(FExternalResourceId Id, uint8 MipmapsToSkip, TFunction<void(TSharedPtr<FImage>)>& ResultCallback)
    {
		MUTABLE_CPUPROFILER_SCOPE(LoadExternalImageAsync);

		check(System);

		if (System->ExternalResourceProvider)
		{
			if (Id.ReferenceResourceId < 0)
			{
				// It's a parameter image
				return System->ExternalResourceProvider->GetImageAsync(Id.ParameterId, MipmapsToSkip, ResultCallback);
			}
			else
			{
				// It's an image reference
				return System->ExternalResourceProvider->GetReferencedImageAsync(Model.Get(), Id.ReferenceResourceId, MipmapsToSkip, ResultCallback);
			}
		}
		else
		{
			// Not found and there is no generator!
			check(false);
		}

		return MakeTuple(UE::Tasks::MakeCompletedTask<void>(), []() -> void {});
	}


	TTuple<UE::Tasks::FTask, TFunction<void()>> CodeRunner::LoadExternalMeshAsync(FExternalResourceId Id, TFunction<void(TSharedPtr<FMesh>)>& ResultCallback)
	{
		MUTABLE_CPUPROFILER_SCOPE(LoadExternalImageAsync);

		check(System);

		if (System->ExternalResourceProvider)
		{
			if (Id.ReferenceResourceId < 0)
			{
				// It's a parameter mesh
				return System->ExternalResourceProvider->GetMeshAsync(Id.ParameterId, ResultCallback);
			}
			else
			{
				// It's a mesh reference
				return System->ExternalResourceProvider->GetReferencedMeshAsync(Model.Get(), Id.ReferenceResourceId, ResultCallback);
			}
		}
		else
		{
			// Not found and there is no generator!
			check(false);
		}

		return MakeTuple(UE::Tasks::MakeCompletedTask<void>(), []() -> void {});
	}

	
    //---------------------------------------------------------------------------------------------
	FExtendedImageDesc CodeRunner::GetExternalImageDesc(FName Id)
	{
		MUTABLE_CPUPROFILER_SCOPE(GetExternalImageDesc);

		check(System);

		if (System->ExternalResourceProvider)
		{
			return System->ExternalResourceProvider->GetImageDesc(Id);
		}
		else
		{
			// Not found and there is no generator!
			check(false);
		}

		return FExtendedImageDesc();
	}

	
    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Conditional( const FScheduledOp& item, const FModel* pModel )
    {
        MUTABLE_CPUPROFILER_SCOPE(RunCode_Conditional);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
		OP::ConditionalArgs args = Program.GetOpArgs<OP::ConditionalArgs>(item.At);

        // Conditionals have the following execution stages:
        // 0: we need to run the condition
        // 1: we need to run the branch
        // 2: we need to fetch the result and store it in this op
        switch( item.Stage )
        {
        case 0:
        {
            AddOp( FScheduledOp( item.At,item,1 ),
                   FScheduledOp( args.condition, item ) );
            break;
        }

        case 1:
        {
            // Get the condition result

            // If there is no expression, we'll assume true.
            bool value = true;
            value = LoadBool( FCacheAddress(args.condition, item.ExecutionIndex, item.ExecutionOptions) );

            OP::ADDRESS resultAt = value ? args.yes : args.no;

            // Schedule the end of this instruction if necessary
            AddOp( FScheduledOp( item.At, item, 2, (uint32)value),
				FScheduledOp( resultAt, item) );

            break;
        }

        case 2:
        {
            OP::ADDRESS resultAt = item.CustomState ? args.yes : args.no;

            // Store the final result
            FCacheAddress cat( item );
            FCacheAddress rat( resultAt, item );
            switch (GetOpDataType(type))
            {
            case DT_BOOL:       StoreBool( cat, LoadBool(rat) ); break;
            case DT_INT:        StoreInt( cat, LoadInt(rat) ); break;
            case DT_SCALAR:     StoreScalar( cat, LoadScalar(rat) ); break;
			case DT_STRING:		StoreString( cat, LoadString( rat ) ); break;
            case DT_COLOUR:		StoreColor( cat, LoadColor( rat ) ); break;
            case DT_PROJECTOR:  StoreProjector( cat, LoadProjector(rat) ); break;
            case DT_MESH:       StoreMesh( cat, LoadMesh(rat) ); break;
            case DT_IMAGE:      StoreImage( cat, LoadImage(rat) ); break;
            case DT_LAYOUT:     StoreLayout( cat, LoadLayout(rat) ); break;
            case DT_INSTANCE:   StoreInstance( cat, LoadInstance(rat) ); break;
			case DT_EXTENSION_DATA: StoreExtensionData( cat, LoadExtensionData(rat) ); break;
            default:
                // Not implemented
                check( false );
            }

            break;
        }

        default:
            check(false);
        }
    }


	//---------------------------------------------------------------------------------------------
	void CodeRunner::RunCode_Switch(const FScheduledOp& item, const FModel* pModel )
	{
		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);

		const uint8* data = Program.GetOpArgsPointer(item.At);

		OP::ADDRESS VarAddress;
		FMemory::Memcpy(&VarAddress, data, sizeof(OP::ADDRESS));
		data += sizeof(OP::ADDRESS);

		OP::ADDRESS DefAddress;
		FMemory::Memcpy(&DefAddress, data, sizeof(OP::ADDRESS));
		data += sizeof(OP::ADDRESS);

		uint32 CaseCount;
		FMemory::Memcpy(&CaseCount, data, sizeof(uint32));
		data += sizeof(uint32);

		switch (item.Stage)
		{
		case 0:
		{
			if (VarAddress)
			{
				AddOp(FScheduledOp(item.At, item, 1), FScheduledOp(VarAddress, item));
			}
			else
			{
				switch (GetOpDataType(type))
				{
				case DT_BOOL:       StoreBool(item, false); break;
				case DT_INT:        StoreInt(item, 0); break;
				case DT_SCALAR:		StoreScalar(item, 0.0f); break;
				case DT_STRING:		StoreString(item, nullptr); break;
				case DT_COLOUR:		StoreColor(item, FVector4f()); break;
				case DT_PROJECTOR:  StoreProjector(item, FProjector()); break;
				case DT_MESH:       StoreMesh(item, nullptr); break;
				case DT_IMAGE:      StoreImage(item, nullptr); break;
				case DT_LAYOUT:     StoreLayout(item, nullptr); break;
				case DT_INSTANCE:   StoreInstance(item, nullptr); break;
				case DT_EXTENSION_DATA: StoreExtensionData(item, MakeShared<FExtensionData>()); break;
				default:
					// Not implemented
					check(false);
				}
			}
			break;
		}

		case 1:
		{
			// Get the variable result
			int32 var = LoadInt(FCacheAddress(VarAddress, item));

			OP::ADDRESS valueAt = DefAddress;
			for (uint32 C = 0; C < CaseCount; ++C)
			{
				int32 Condition;
				FMemory::Memcpy(&Condition, data, sizeof(int32));
				data += sizeof(int32);

				OP::ADDRESS At;
				FMemory::Memcpy(&At, data, sizeof(OP::ADDRESS));
				data += sizeof(OP::ADDRESS);

				if (At && var == (int32)Condition)
				{
					valueAt = At;
					break; 
				}
			}

            // Schedule the end of this instruction if necessary
            AddOp( FScheduledOp( item.At, item, 2, valueAt ),
				   FScheduledOp( valueAt, item ) );

            break;
        }

        case 2:
        {
			OP::ADDRESS resultAt = OP::ADDRESS(item.CustomState);

            // Store the final result
            FCacheAddress cat( item );
            FCacheAddress rat( resultAt, item );
            switch (GetOpDataType(type))
            {
            case DT_BOOL:       StoreBool( cat, LoadBool(rat) ); break;
            case DT_INT:        StoreInt( cat, LoadInt(rat) ); break;
            case DT_SCALAR:     StoreScalar( cat, LoadScalar(rat) ); break;
            case DT_STRING:		StoreString( cat, LoadString( rat ) ); break;
            case DT_COLOUR:		StoreColor( cat, LoadColor( rat ) ); break;
            case DT_PROJECTOR:  StoreProjector( cat, LoadProjector(rat) ); break;
			case DT_MESH:       StoreMesh( cat, LoadMesh(rat) ); break;
            case DT_IMAGE:      StoreImage( cat, LoadImage(rat) ); break;
            case DT_LAYOUT:     StoreLayout( cat, LoadLayout(rat) ); break;
            case DT_INSTANCE:   StoreInstance( cat, LoadInstance(rat) ); break;
			case DT_EXTENSION_DATA: StoreExtensionData( cat, LoadExtensionData(rat) ); break;
            default:
                // Not implemented
                check( false );
            }

            break;
        }

        default:
            check(false);
        }
    }


    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Instance(const FScheduledOp& item, const FModel* pModel, uint32 lodMask )
    {
        MUTABLE_CPUPROFILER_SCOPE(RunCode_Instance);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::IN_ADDVECTOR:
        {
			OP::InstanceAddArgs args = Program.GetOpArgs<OP::InstanceAddArgs>(item.At);

            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.instance, item),
                           FScheduledOp( args.value, item) );
                break;

            case 1:
            {
                TSharedPtr<const FInstance> Base = LoadInstance( FCacheAddress(args.instance,item) );
				TSharedPtr<FInstance> Result;
                if (!Base)
                {
                    Result = MakeShared<FInstance>();
                }
                else
                {
					Result = mu::CloneOrTakeOver<FInstance>(Base);
                }

                if ( args.value )
                {
					FVector4f value = LoadColor( FCacheAddress(args.value,item) );

                    OP::ADDRESS nameAd = args.name;
                    check(  nameAd < (uint32)Program.ConstantStrings.Num() );
                    const FString& Name = Program.ConstantStrings[ nameAd ];

                    Result->GetPrivate()->AddVector( 0, 0, 0, value, FName(Name) );
                }
                StoreInstance( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IN_ADDSCALAR:
        {
			OP::InstanceAddArgs args = Program.GetOpArgs<OP::InstanceAddArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.instance, item),
                           FScheduledOp( args.value, item) );
                break;

            case 1:
            {
                TSharedPtr<const FInstance> Base = LoadInstance( FCacheAddress(args.instance,item) );
                TSharedPtr<FInstance> Result;
                if (!Base)
                {
                    Result = MakeShared<FInstance>();
                }
                else
                {
                    Result = mu::CloneOrTakeOver<FInstance>(Base);
                }

                if ( args.value )
                {
                    float value = LoadScalar( FCacheAddress(args.value,item) );

                    OP::ADDRESS nameAd = args.name;
                    check(  nameAd < (uint32)Program.ConstantStrings.Num() );
                    const FString& Name = Program.ConstantStrings[ nameAd ];

                    Result->GetPrivate()->AddScalar( 0, 0, 0, value, FName(Name));
                }
                StoreInstance( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IN_ADDSTRING:
        {
			OP::InstanceAddArgs args = Program.GetOpArgs<OP::InstanceAddArgs>( item.At );
            switch ( item.Stage )
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1 ), FScheduledOp( args.instance, item ),
                           FScheduledOp( args.value, item ) );
                break;

            case 1:
            {
                TSharedPtr<const FInstance> Base =
                    LoadInstance( FCacheAddress( args.instance, item ) );
                TSharedPtr<FInstance> Result;
                if ( !Base )
                {
                    Result = MakeShared<FInstance>();
                }
                else
                {
					Result = mu::CloneOrTakeOver<FInstance>(Base);
				}

                if ( args.value )
                {
                    TSharedPtr<const String> value = LoadString( FCacheAddress( args.value, item ) );

                    OP::ADDRESS nameAd = args.name;
                    check( nameAd < (uint32)Program.ConstantStrings.Num() );
                    const FString& Name = Program.ConstantStrings[nameAd];

                    Result->GetPrivate()->AddString( 0, 0, 0, value->GetValue(), FName(Name) );
                }
                StoreInstance( item, Result );
                break;
            }

            default:
                check( false );
            }

            break;
        }

        case EOpType::IN_ADDCOMPONENT:
        {
			OP::InstanceAddArgs args = Program.GetOpArgs<OP::InstanceAddArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.instance, item),
                           FScheduledOp( args.value, item) );
                break;

            case 1:
            {
				TSharedPtr<const FInstance> Base = LoadInstance( FCacheAddress(args.instance,item) );
				TSharedPtr<FInstance> Result;
                if (!Base)
                {
                    Result = MakeShared<FInstance>();
                }
                else
                {
					Result = mu::CloneOrTakeOver<FInstance>(Base);
				}

                if ( args.value )
                {
                    TSharedPtr<const FInstance> pComp = LoadInstance( FCacheAddress(args.value,item) );

                    int32 NewComponentIndex = Result->GetPrivate()->AddComponent();

                    if ( !pComp->GetPrivate()->Components.IsEmpty() )
                    {
                        Result->GetPrivate()->Components[NewComponentIndex] = pComp->GetPrivate()->Components[0];

						// Id
                    	Result->GetPrivate()->Components[NewComponentIndex].Id = args.ExternalId;
                    }
                }
                StoreInstance( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IN_ADDSURFACE:
        {
			OP::InstanceAddArgs args = Program.GetOpArgs<OP::InstanceAddArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.instance, item),
                           FScheduledOp( args.value, item) );
                break;

            case 1:
            {
				TSharedPtr<const FInstance> Base = LoadInstance( FCacheAddress(args.instance,item) );

				TSharedPtr<FInstance> Result;
				if (Base)
				{
					Result = mu::CloneOrTakeOver<FInstance>(Base);
				}
				else
				{
					Result = MakeShared<FInstance>();
				}

                // Empty surfaces are ok, they still need to be created, because they may contain
                // additional information like internal or external IDs
                //if ( args.value )
                {
					TSharedPtr<const FInstance> pSurf = LoadInstance( FCacheAddress(args.value,item) );

                    int32 sindex = Result->GetPrivate()->AddSurface( 0, 0 );

                    // Surface data
                    if (pSurf
                            &&
                            pSurf->GetPrivate()->Components.Num()
                            &&
                            pSurf->GetPrivate()->Components[0].LODs.Num()
                            &&
                            pSurf->GetPrivate()->Components[0].LODs[0].Surfaces.Num())
                    {
                        Result->GetPrivate()->Components[0].LODs[0].Surfaces[sindex] =
                            pSurf->GetPrivate()->Components[0].LODs[0].Surfaces[0];
                    }

                    // Name
                    OP::ADDRESS nameAd = args.name;
                    check( nameAd < (uint32)Program.ConstantStrings.Num() );
                    const FString& Name = Program.ConstantStrings[ nameAd ];
                    Result->GetPrivate()->SetSurfaceName( 0, 0, sindex, FName(Name) );

                    // IDs
                    Result->GetPrivate()->Components[0].LODs[0].Surfaces[sindex].InternalId = args.id;
                    Result->GetPrivate()->Components[0].LODs[0].Surfaces[sindex].ExternalId = args.ExternalId;
                    Result->GetPrivate()->Components[0].LODs[0].Surfaces[sindex].SharedId = args.SharedSurfaceId;
                }
                StoreInstance( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IN_ADDLOD:
        {
			const uint8* Data = Program.GetOpArgsPointer(item.At);

			uint8 LODCount;
			FMemory::Memcpy(&LODCount, Data, sizeof(uint8));
			Data += sizeof(uint8);

			switch (item.Stage)
            {
            case 0:
            {                
                TArray<FScheduledOp> deps;
                for (uint8 LODIndex=0; LODIndex <LODCount; ++LODIndex)
                {
					OP::ADDRESS LODAddress;
					FMemory::Memcpy(&LODAddress, Data, sizeof(OP::ADDRESS));
					Data += sizeof(OP::ADDRESS);

                    if (LODAddress)
                    {
                        bool bSelectedLod = ( (1<< LODIndex) & lodMask ) != 0;

                        if (bSelectedLod)
                        {
                            deps.Emplace(LODAddress, item);
                        }
                    }
                }

                AddOp( FScheduledOp( item.At, item, 1), deps );

                break;
            }

            case 1:
            {
                // Assemble result
				TSharedPtr<FInstance> Result = MakeShared<FInstance>();
				int32 ComponentIndex = Result->GetPrivate()->AddComponent();

                for (uint8 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
                {
					OP::ADDRESS LODAddress;
					FMemory::Memcpy(&LODAddress, Data, sizeof(OP::ADDRESS));
					Data += sizeof(OP::ADDRESS);
					
					if ( LODAddress )
                    {						
						bool bIsSelectedLod = ( (1<<LODIndex) & lodMask ) != 0;

						// Add an empty LOD even if not selected.
						int32 InstanceLODIndex = Result->GetPrivate()->AddLOD(ComponentIndex);
						
						if (bIsSelectedLod)
                        {
							TSharedPtr<const FInstance> pLOD = LoadInstance( FCacheAddress(LODAddress,item) );

                            // In a degenerated case, the returned pLOD may not have an LOD inside
 							if (!pLOD->GetPrivate()->Components.IsEmpty()
								&&
								!pLOD->GetPrivate()->Components[0].LODs.IsEmpty())
							{
								Result->GetPrivate()->Components[ComponentIndex].LODs[InstanceLODIndex] = pLOD->GetPrivate()->Components[0].LODs[0];
							}
						}
                    }
                }

                StoreInstance( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

		case EOpType::IN_ADDEXTENSIONDATA:
		{
			OP::InstanceAddExtensionDataArgs Args = Program.GetOpArgs<OP::InstanceAddExtensionDataArgs>(item.At);
			switch (item.Stage)
			{
				case 0:
				{
					// Must pass in an Instance op and FExtensionData op
					check(Args.Instance);
					check(Args.ExtensionData);

					TArray<FScheduledOp> Dependencies;
					Dependencies.Emplace(Args.Instance, item);
					Dependencies.Emplace(Args.ExtensionData, item);

					AddOp(FScheduledOp(item.At, item, 1), Dependencies);

					break;
				}

				case 1:
				{
					// Assemble result
					TSharedPtr<const FInstance> InstanceOpResult = LoadInstance(FCacheAddress(Args.Instance, item));

					TSharedPtr<FInstance> Result = mu::CloneOrTakeOver<FInstance>(InstanceOpResult);

					if (TSharedPtr<const FExtensionData> ExtensionData = LoadExtensionData(FCacheAddress(Args.ExtensionData, item)))
					{
						const OP::ADDRESS NameAddress = Args.ExtensionDataName;
						check(NameAddress < (uint32)Program.ConstantStrings.Num());
						const FString& NameString = Program.ConstantStrings[NameAddress];

						Result->GetPrivate()->AddExtensionData(ExtensionData, FName(NameString) );
					}

					StoreInstance(item, Result);
					break;
				}

				default:
					check(false);
			}
			
			break;
		}

        default:
                check(false);
        }
    }


    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_InstanceAddResource(const FScheduledOp& item, const TSharedPtr<const FModel>& InModel, const FParameters* InParams )
    {
		MUTABLE_CPUPROFILER_SCOPE(RunCode_InstanceAddResource);

		if (!InModel || !System)
		{
			return;
		}

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::IN_ADDMESH:
        {
			OP::InstanceAddArgs args = Program.GetOpArgs<OP::InstanceAddArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
				// We don't build the resources when building instance: just store ids for them.
				AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.instance, item) );
                break;

            case 1:
            {
                TSharedPtr<const FInstance> Base = LoadInstance( FCacheAddress(args.instance,item) );
                TSharedPtr<FInstance> Result;
                if (!Base)
                {
                    Result = MakeShared<FInstance>();
                }
                else
                {
					Result = mu::CloneOrTakeOver<FInstance>(Base);
				}

                if ( args.value )
                {
					FResourceID MeshId = System->WorkingMemoryManager.GetResourceKey(InModel,InParams,args.relevantParametersListIndex, args.value);
					OP::ADDRESS NameAd = args.name;
					check(NameAd < (uint32)Program.ConstantStrings.Num());
					const FString& Name = Program.ConstantStrings[NameAd];
					Result->GetPrivate()->SetMesh(0, 0, MeshId, FName(Name));
                }
                StoreInstance( item, Result );
                break;
            }

            default:
                check(false);
            }
            break;
        }

        case EOpType::IN_ADDIMAGE:
        {
			OP::InstanceAddArgs args = Program.GetOpArgs<OP::InstanceAddArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
				// We don't build the resources when building instance: just store ids for them.
				AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.instance, item) );
                break;

            case 1:
            {
                TSharedPtr<const FInstance> Base = LoadInstance( FCacheAddress(args.instance,item) );
                TSharedPtr<FInstance> Result;
                if (!Base)
                {
                    Result = MakeShared<FInstance>();
                }
                else
                {
					Result = mu::CloneOrTakeOver<FInstance>(Base);
				}

                if ( args.value )
                {
					FResourceID ImageId = System->WorkingMemoryManager.GetResourceKey(InModel, InParams, args.relevantParametersListIndex, args.value);
					OP::ADDRESS NameAd = args.name;
					check(NameAd < (uint32)Program.ConstantStrings.Num());
					const FString& Name = Program.ConstantStrings[NameAd];
					Result->GetPrivate()->AddImage(0, 0, 0, ImageId, FName(Name) );
                }
                StoreInstance( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        default:
			check(false);
        }
    }


    //---------------------------------------------------------------------------------------------
    bool CodeRunner::RunCode_ConstantResource(const FScheduledOp& item, const FModel* pModel )
    {
		MUTABLE_CPUPROFILER_SCOPE(RunCode_Constant);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::ME_CONSTANT:
        {
			OP::MeshConstantArgs args = Program.GetOpArgs<OP::MeshConstantArgs>(item.At);

            FConstantResourceIndex ResourceIndex = *reinterpret_cast<const FConstantResourceIndex*>(&args.value);

            TSharedPtr<const FMesh> SourceConst;
			Program.GetConstant(ResourceIndex, SourceConst);

			check(SourceConst);
			TSharedPtr<FMesh> Source = CreateMesh(SourceConst->GetDataSize());
			Source->CopyFrom(*SourceConst);

            // Set the separate skeleton if necessary
            if (args.skeleton >= 0)
            {
                check(Program.ConstantSkeletons.Num() > args.skeleton);
                TSharedPtr<const FSkeleton> pSkeleton = Program.ConstantSkeletons[args.skeleton];
                Source->SetSkeleton(pSkeleton);
            }

			if (args.physicsBody >= 0)
			{
                check(Program.ConstantPhysicsBodies.Num() > args.physicsBody);
                TSharedPtr<const FPhysicsBody> pPhysicsBody = Program.ConstantPhysicsBodies[args.physicsBody];
                Source->SetPhysicsBody(pPhysicsBody);
			}

            StoreMesh(item, Source);
			//UE_LOG(LogMutableCore, Log, TEXT("Set mesh constant %d."), item.At);
            break;
        }

        case EOpType::IM_CONSTANT:
        {
			OP::ResourceConstantArgs args = Program.GetOpArgs<OP::ResourceConstantArgs>(item.At);
            OP::ADDRESS cat = args.value;

			int32 MipsToSkip = item.ExecutionOptions;
            TSharedPtr<const FImage> Source;
			Program.GetConstant(cat, Source, MipsToSkip, [this](int32 x, int32 y, int32 m, EImageFormat f, EInitializationType i)
				{
					return CreateImage(x, y, m, f, i);
				});

			// Assume the ROM has been loaded previously in a task generated at IssueOp
			if (!Source)
			{
				return false;
			}

            StoreImage( item, Source );
			//UE_LOG(LogMutableCore, Log, TEXT("Set image constant %d."), item.At);
			break;
        }

		case EOpType::ED_CONSTANT:
		{
			OP::ResourceConstantArgs Args = Program.GetOpArgs<OP::ResourceConstantArgs>(item.At);

			// Assume the ROM has been loaded previously
			TSharedPtr<const mu::FExtensionData> SourceConst;
			Program.GetExtensionDataConstant(Args.value, SourceConst);

			check(SourceConst);

            StoreExtensionData(item, SourceConst);
            break;
		}

        default:
            if (type!=EOpType::NONE)
            {
                // Operation not implemented
                check( false );
            }
            break;
        }

		// Success
		return true;
    }

    //---------------------------------------------------------------------------------------------
	void CodeRunner::RunCode_Mesh(const FScheduledOp& item, const FModel* pModel )
    {
		MUTABLE_CPUPROFILER_SCOPE(RunCode_Mesh);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);

        switch (type)
        {

		case EOpType::ME_REFERENCE:
		{
			OP::ResourceReferenceArgs Args = Program.GetOpArgs<OP::ResourceReferenceArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				TSharedPtr<FMesh> Result;
				if (Args.ForceLoad)
				{
					// This should never be reached because it should have been caught as a Task in IssueOp
					check(false);
				}
				else
				{
					Result = FMesh::CreateAsReference(Args.ID, false);
				}
				StoreMesh(item, Result);
				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::ME_APPLYLAYOUT:
        {
			OP::MeshApplyLayoutArgs args = Program.GetOpArgs<OP::MeshApplyLayoutArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				AddOp(FScheduledOp(item.At, item, 1),
					FScheduledOp(args.mesh, item),
					FScheduledOp(args.layout, item));
				break;
			}
            case 1:
            {
           		MUTABLE_CPUPROFILER_SCOPE(ME_APPLYLAYOUT)
            		
                TSharedPtr<const FMesh> Base = LoadMesh(FCacheAddress(args.mesh, item));

                if (Base)
                {
					TSharedPtr<FMesh> Result = CloneOrTakeOver(Base);

                    TSharedPtr<const FLayout> Layout = LoadLayout(FCacheAddress(args.layout, item));
                    int32 texCoordsSet = args.channel;

                    MeshApplyLayout(Result.Get(), Layout.Get(), texCoordsSet);
					
					StoreMesh(item, Result);
                }
				else
				{
					StoreMesh(item, nullptr);
				}


                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_DIFFERENCE:
        {
			const uint8* data = Program.GetOpArgsPointer(item.At);

			OP::ADDRESS BaseAt = 0;
			FMemory::Memcpy(&BaseAt, data, sizeof(OP::ADDRESS)); 
			data += sizeof(OP::ADDRESS);

			OP::ADDRESS TargetAt = 0;
			FMemory::Memcpy(&TargetAt, data, sizeof(OP::ADDRESS)); 
			data += sizeof(OP::ADDRESS);

            switch (item.Stage)
            {
            case 0:
			{
				if (BaseAt && TargetAt)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(BaseAt, item),
						FScheduledOp(TargetAt, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
       	        MUTABLE_CPUPROFILER_SCOPE(ME_DIFFERENCE)

                TSharedPtr<const FMesh> Base = LoadMesh(FCacheAddress(BaseAt,item));
                TSharedPtr<const FMesh> pTarget = LoadMesh(FCacheAddress(TargetAt,item));

				TArray<EMeshBufferSemantic, TInlineAllocator<8>> Semantics;
				TArray<int32, TInlineAllocator<8>> SemanticIndices;

				uint8 bIgnoreTextureCoords = 0;
				FMemory::Memcpy(&bIgnoreTextureCoords, data, sizeof(uint8)); 
				data += sizeof(uint8);

				uint8 NumChannels = 0;
				FMemory::Memcpy(&NumChannels, data, sizeof(uint8)); 
				data += sizeof(uint8);

                for (uint8 i = 0; i < NumChannels; ++i)
                {
					uint8 Semantic = 0;
					FMemory::Memcpy(&Semantic, data, sizeof(uint8)); 
					data += sizeof(uint8);
					
					uint8 SemanticIndex = 0;
					FMemory::Memcpy(&SemanticIndex, data, sizeof(uint8)); 
					data += sizeof(uint8);

					Semantics.Add(EMeshBufferSemantic(Semantic));
					SemanticIndices.Add(SemanticIndex);
                }

				TSharedPtr<FMesh> Result = CreateMesh();
				bool bOutSuccess = false;
                MeshDifference(Result.Get(), Base.Get(), pTarget.Get(),
                               NumChannels, Semantics.GetData(), SemanticIndices.GetData(),
                               bIgnoreTextureCoords != 0, bOutSuccess);
				Release(Base);
				Release(pTarget);

                StoreMesh(item, Result);
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_MORPH:
        {
			const uint8* Data = Program.GetOpArgsPointer(item.At);

			OP::ADDRESS FactorAt = 0;
			FMemory::Memcpy(&FactorAt, Data, sizeof(OP::ADDRESS)); 
			Data += sizeof(OP::ADDRESS);
			
			OP::ADDRESS BaseAt = 0;
			FMemory::Memcpy(&BaseAt, Data, sizeof(OP::ADDRESS)); 
			Data += sizeof(OP::ADDRESS);

			OP::ADDRESS TargetAt = 0;
			FMemory::Memcpy(&TargetAt, Data, sizeof(OP::ADDRESS)); 
			Data += sizeof(OP::ADDRESS);

			switch (item.Stage)
            {
            case 0:
                if (BaseAt)
                {
                    AddOp(FScheduledOp(item.At, item, 1),
                           FScheduledOp(FactorAt, item));
                }
                else
                {
                    StoreMesh(item, nullptr);
                }
                break;

            case 1:
            {
                MUTABLE_CPUPROFILER_SCOPE(ME_MORPH_1)

                float Factor = LoadScalar(FCacheAddress(FactorAt, item));

                // Factor goes from -1 to 1 across all targets. [0 - 1] represents positive morphs, while [-1, 0) represent negative morphs.
				Factor = FMath::Clamp(Factor, -1.0f, 1.0f); // Is the factor not in range [-1, 1], it will index a non existing morph.

                FScheduledOpData OpHeapData;
				OpHeapData.Interpolate.Bifactor = Factor;
				uint32 DataAddress = uint32(HeapData.Add(OpHeapData));

                // No morph
				if (FMath::IsNearlyZero(Factor))
                {                        
                    AddOp(FScheduledOp(item.At, item, 2, DataAddress),
						FScheduledOp(BaseAt, item));
                }
                // The Morph, partial or full
                else
                {
                    // We will need the base again
                    AddOp(FScheduledOp(item.At, item, 2, DataAddress),
						FScheduledOp(BaseAt, item),
						FScheduledOp(TargetAt, item));
                }

                break;
            }

            case 2:
            {
       		    MUTABLE_CPUPROFILER_SCOPE(ME_MORPH_2)

                TSharedPtr<const FMesh> BaseMesh = LoadMesh(FCacheAddress(BaseAt, item));

                // Factor from 0 to 1 between the two targets
                const FScheduledOpData& OpHeapData = HeapData[item.CustomState];
                float Factor = OpHeapData.Interpolate.Bifactor;

                if (BaseMesh)
                {
					// No morph
					if (FMath::IsNearlyZero(Factor))
                    {
						StoreMesh(item, BaseMesh);
                    }
					// The Morph, partial or full
                    else 
                    {
                        TSharedPtr<const FMesh> MorphMesh = LoadMesh(FCacheAddress(TargetAt, item));
						
						if (MorphMesh)
						{
							TSharedPtr<FMesh> Result = CloneOrTakeOver(BaseMesh);
							MeshMorph(Result.Get(), MorphMesh.Get(), Factor);

							Release(MorphMesh);
							StoreMesh(item, Result);
						}
						else
						{
							StoreMesh(item, BaseMesh);
						}
                    }
                }
				else
				{
					StoreMesh(item, nullptr);
				}

                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_MERGE:
        {
			OP::MeshMergeArgs args = Program.GetOpArgs<OP::MeshMergeArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				AddOp(FScheduledOp(item.At, item, 1),
					FScheduledOp(args.base, item),
					FScheduledOp(args.added, item));
				break;
			}
            case 1:
            {
				MUTABLE_CPUPROFILER_SCOPE(ME_MERGE_1)

                TSharedPtr<const FMesh> pA = LoadMesh(FCacheAddress(args.base, item));
                TSharedPtr<const FMesh> pB = LoadMesh(FCacheAddress(args.added, item));

                if (pA && pB && pA->GetVertexCount() && pB->GetVertexCount())
                {
					check(!pA->IsReference() && !pB->IsReference());

					FMeshMergeScratchMeshes Scratch;
					Scratch.FirstReformat = CreateMesh();
					Scratch.SecondReformat = CreateMesh();

					TSharedPtr<FMesh> Result = CreateMesh(pA->GetDataSize() + pB->GetDataSize());

					MeshMerge(Result.Get(), pA.Get(), pB.Get(), !args.newSurfaceID, Scratch);

					Release(Scratch.FirstReformat);
					Release(Scratch.SecondReformat);

                    if (args.newSurfaceID)
                    {
						check(pB->GetSurfaceCount() == 1);
						Result->Surfaces.Last().Id = args.newSurfaceID;
                    }

					Release(pA);
					Release(pB);
					StoreMesh(item, Result);
                }
                else if (pA && (pA->GetVertexCount() || pA->IsReference()))
                {
					Release(pB);
					StoreMesh(item, pA);
                }
                else if (pB && (pB->GetVertexCount() || pB->IsReference()))
                {
					TSharedPtr<FMesh> Result = CloneOrTakeOver(pB);

                    check(Result->IsReference() || (Result->GetSurfaceCount() == 1) );

                    if (Result->GetSurfaceCount() > 0 && args.newSurfaceID)
                    {
                        Result->Surfaces.Last().Id = args.newSurfaceID;
                    }

					Release(pA);
					StoreMesh(item, Result);
                }
                else
                {
					Release(pA);
					Release(pB);
					StoreMesh(item, CreateMesh());
                }

                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_MASKCLIPMESH:
        {
			OP::MeshMaskClipMeshArgs args = Program.GetOpArgs<OP::MeshMaskClipMeshArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				AddOp(FScheduledOp(item.At, item, 1),
					FScheduledOp(args.source, item),
					FScheduledOp(args.clip, item));
				break;
			}
            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(ME_MASKCLIPMESH_1)
            		
                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source, item));
                TSharedPtr<const FMesh> pClip = LoadMesh(FCacheAddress(args.clip, item));

                // Only if both are valid.
                if (Source.Get() && pClip.Get())
                {
					TSharedPtr<FMesh> Result = CreateMesh();

					bool bOutSuccess = false;
                    MeshMaskClipMesh(Result.Get(), Source.Get(), pClip.Get(), bOutSuccess);
					
					Release(Source);
					Release(pClip);
					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, nullptr);
					}
					else
					{
						StoreMesh(item, Result);
					}
                }
				else
				{
					Release(Source);
					Release(pClip);
					StoreMesh(item, nullptr);
				}

                break;
            }

            default:
                check(false);
            }

            break;
        }

		case EOpType::ME_MASKCLIPUVMASK:
		{
			OP::MeshMaskClipUVMaskArgs args = Program.GetOpArgs<OP::MeshMaskClipUVMaskArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				AddOp(FScheduledOp(item.At, item, 1),
					FScheduledOp(args.Source, item),
					FScheduledOp(args.UVSource, item),
					FScheduledOp(args.MaskImage, item),
					FScheduledOp(args.MaskLayout, item));
				break;
			}
			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_MASKCLIPUVMASK_1);

				TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.Source, item));
				TSharedPtr<const FMesh> UVSource = LoadMesh(FCacheAddress(args.UVSource, item));
				TSharedPtr<const FImage> MaskImage = LoadImage(FCacheAddress(args.MaskImage, item));
				TSharedPtr<const FLayout> MaskLayout = LoadLayout(FCacheAddress(args.MaskLayout, item));

				// Only if both are valid.
				if (Source.Get() && MaskImage.Get())
				{
					TSharedPtr<FMesh> Result = CreateMesh();

					bool bOutSuccess = false;
					MakeMeshMaskFromUVMask(Result.Get(), Source.Get(), UVSource.Get(), MaskImage.Get(), args.LayoutIndex, bOutSuccess);

					Release(Source);
					Release(UVSource);
					Release(MaskImage);
					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, nullptr);
					}
					else
					{
						StoreMesh(item, Result);
					}
				}
				else if (Source.Get() && MaskLayout.Get())
				{					
					TSharedPtr<FMesh> Result = CreateMesh();

					bool bOutSuccess = false;
					MakeMeshMaskFromLayout(Result.Get(), Source.Get(), UVSource.Get(), MaskLayout.Get(), args.LayoutIndex, bOutSuccess);

					Release(Source);
					Release(UVSource);
					Release(MaskImage);
					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, nullptr);
					}
					else
					{
						StoreMesh(item, Result);
					}
				}
				else
				{
					Release(Source);
					Release(UVSource);
					Release(MaskImage);
					StoreMesh(item, nullptr);
				}

				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::ME_MASKDIFF:
        {
			OP::MeshMaskDiffArgs args = Program.GetOpArgs<OP::MeshMaskDiffArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				AddOp(FScheduledOp(item.At, item, 1),
					FScheduledOp(args.source, item),
					FScheduledOp(args.fragment, item));
				break;
			}
            case 1:
            {
           		MUTABLE_CPUPROFILER_SCOPE(ME_MASKDIFF_1)
            		
                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source, item));
                TSharedPtr<const FMesh> pClip = LoadMesh(FCacheAddress(args.fragment, item));

                // Only if both are valid.
                if (Source.Get() && pClip.Get())
                {
					TSharedPtr<FMesh> Result = CreateMesh();

					bool bOutSuccess = false;
                    MeshMaskDiff(Result.Get(), Source.Get(), pClip.Get(), bOutSuccess);

					Release(Source);
					Release(pClip);

					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, nullptr);
					}
					else
					{
						StoreMesh(item, Result);
					}
                }
				else
				{
					Release(Source);
					Release(pClip);
					StoreMesh(item, nullptr);
				}

                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_FORMAT:
        {
			OP::MeshFormatArgs args = Program.GetOpArgs<OP::MeshFormatArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				if (args.source && args.format)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.source, item),
						FScheduledOp(args.format, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(ME_FORMAT_1)
            		
                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source,item));
                TSharedPtr<const FMesh> Format = LoadMesh(FCacheAddress(args.format,item));

				if (Source && Source->IsReference())
				{
					Release(Format);
					StoreMesh(item, Source);
				}
				else if (Source)
				{
					uint8 Flags = args.Flags;
					if (!Format && !(Flags & OP::MeshFormatArgs::ResetBufferIndices))
					{
						StoreMesh(item, Source);
					}
					else if (!Format)
					{
						TSharedPtr<FMesh> Result = CloneOrTakeOver(Source);

						if (Flags & OP::MeshFormatArgs::ResetBufferIndices)
						{
							Result->ResetBufferIndices();
						}

						StoreMesh(item, Result);
					}
					else
					{
						TSharedPtr<FMesh> Result = CreateMesh();

						bool bOutSuccess = false;
						MeshFormat(Result.Get(), Source.Get(), Format.Get(),
							true,
							(Flags & OP::MeshFormatArgs::Vertex) != 0,
							(Flags & OP::MeshFormatArgs::Index) != 0,
							(Flags & OP::MeshFormatArgs::IgnoreMissing) != 0,
							bOutSuccess);

						check(bOutSuccess);

						if (Flags & OP::MeshFormatArgs::ResetBufferIndices)
						{
							Result->ResetBufferIndices();
						}

						if (Flags & OP::MeshFormatArgs::OptimizeBuffers)
						{
							MUTABLE_CPUPROFILER_SCOPE(MeshOptimizeBuffers)
							MeshOptimizeBuffers(Result.Get());
						}

						Release(Source);
						Release(Format);
						StoreMesh(item, Result);
					}
				}
				else
				{
					Release(Format);
					StoreMesh(item, nullptr);
				}
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_EXTRACTLAYOUTBLOCK:
        {
            const uint8* data = Program.GetOpArgsPointer(item.At);

            OP::ADDRESS source;
            FMemory::Memcpy( &source, data, sizeof(OP::ADDRESS) );
            data += sizeof(OP::ADDRESS);

            uint16 LayoutIndex;
			FMemory::Memcpy( &LayoutIndex, data, sizeof(uint16) );
            data += sizeof(uint16);

            uint16 blockCount;
			FMemory::Memcpy( &blockCount, data, sizeof(uint16) );
            data += sizeof(uint16);

            switch (item.Stage)
            {
            case 0:
			{
				if (source)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(source, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
				MUTABLE_CPUPROFILER_SCOPE(ME_EXTRACTLAYOUTBLOCK_1)

                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(source, item));

                // Access with memcpy necessary for unaligned memory access issues.
                uint64 blocks[512];
				check(blockCount< 512);
				FMemory::Memcpy(blocks, data, sizeof(uint64)*FMath::Min(512,int32(blockCount)));

				if (Source)
				{
					TSharedPtr<FMesh> Result = CreateMesh();
					bool bOutSuccess;

					if (blockCount > 0)
					{
						MeshExtractLayoutBlock(Result.Get(), Source.Get(), LayoutIndex, blockCount, blocks, bOutSuccess);
					}
					else
					{
						MeshExtractLayoutBlock(Result.Get(), Source.Get(), LayoutIndex, bOutSuccess);
					}

					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, Source);
					}
					else
					{
						Release(Source);
						StoreMesh(item, Result);
					}
				}
				else
				{
					StoreMesh(item, nullptr);
				}
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_TRANSFORM:
        {
			OP::MeshTransformArgs args = Program.GetOpArgs<OP::MeshTransformArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				if (args.source)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.source, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
           		MUTABLE_CPUPROFILER_SCOPE(ME_TRANSFORM_1)
            		
                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source,item));

                const FMatrix44f& mat = Program.ConstantMatrices[args.matrix];

				TSharedPtr<FMesh> Result = CreateMesh(Source ? Source->GetDataSize() : 0);

				bool bOutSuccess = false;
                MeshTransform(Result.Get(), Source.Get(), mat, bOutSuccess);

				if (!bOutSuccess)
				{
					Release(Result);
					StoreMesh(item, Source);
				}
				else
				{
					Release(Source);
					StoreMesh(item, Result);
				}
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_CLIPMORPHPLANE:
        {
			OP::MeshClipMorphPlaneArgs args = Program.GetOpArgs<OP::MeshClipMorphPlaneArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				if (args.source)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.source, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
           		MUTABLE_CPUPROFILER_SCOPE(ME_CLIPMORPHPLANE_1)
            		
                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source, item));

                check(args.morphShape < (uint32)pModel->GetPrivate()->Program.ConstantShapes.Num());

                // Should be an ellipse
                const FShape& morphShape = Program.ConstantShapes[args.morphShape];

                const FVector3f& origin = morphShape.position;
                const FVector3f& normal = morphShape.up;

				bool bRemoveFaceIfAllVerticesCulled = args.FaceCullStrategy==EFaceCullStrategy::AllVerticesCulled;

                if (args.VertexSelectionType == EClipVertexSelectionType::Shape)
                {
                    check(args.vertexSelectionShapeOrBone < (uint32)pModel->GetPrivate()->Program.ConstantShapes.Num());

                    // Should be None or an axis aligned box
                    const FShape& selectionShape = Program.ConstantShapes[args.vertexSelectionShapeOrBone];

					TSharedPtr<FMesh> Result = CreateMesh(Source ? Source->GetDataSize() : 0);

					bool bOutSuccess = false;
					MeshClipMorphPlane(Result.Get(), Source.Get(), origin, normal, args.dist, args.factor, morphShape.size[0], morphShape.size[1], morphShape.size[2], selectionShape, bRemoveFaceIfAllVerticesCulled, bOutSuccess, nullptr, -1);
					
					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, Source);
					}
					else
					{
						Release(Source);
						StoreMesh(item, Result);
					}
                }

				else if (args.VertexSelectionType == EClipVertexSelectionType::BoneHierarchy)
				{
					FShape selectionShape;
					selectionShape.type = (uint8)FShape::Type::None;

					TSharedPtr<FMesh> Result = CreateMesh(Source->GetDataSize());

					check(args.vertexSelectionShapeOrBone <= MAX_uint32);
					const FBoneName Bone(args.vertexSelectionShapeOrBone);

					bool bOutSuccess = false;
					MeshClipMorphPlane(Result.Get(), Source.Get(), origin, normal, args.dist, args.factor, morphShape.size[0], morphShape.size[1], morphShape.size[2], selectionShape, bRemoveFaceIfAllVerticesCulled, bOutSuccess, &Bone, args.maxBoneRadius);

					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, Source);
					}
					else
					{
						Release(Source);
						StoreMesh(item, Result);
					}
                }
                else
                {
                    // No vertex selection
                    FShape selectionShape;
                    selectionShape.type = (uint8)FShape::Type::None;

					TSharedPtr<FMesh> Result = CreateMesh(Source ? Source->GetDataSize() : 0);

					bool bOutSuccess = false;
					MeshClipMorphPlane(Result.Get(), Source.Get(), origin, normal, args.dist, args.factor, morphShape.size[0], morphShape.size[1], morphShape.size[2], selectionShape, bRemoveFaceIfAllVerticesCulled, bOutSuccess, nullptr, -1.0f);

					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, Source);
					}
					else
					{
						Release(Source);
						StoreMesh(item, Result);
					}
                }

                break;
            }

            default:
                check(false);
            }

            break;
        }


        case EOpType::ME_CLIPWITHMESH:
        {
			OP::MeshClipWithMeshArgs args = Program.GetOpArgs<OP::MeshClipWithMeshArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				if (args.source)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.source, item),
						FScheduledOp(args.clipMesh, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}

				break;
			}
            case 1:
            {
				MUTABLE_CPUPROFILER_SCOPE(ME_CLIPWITHMESH_1)

                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source, item));
                TSharedPtr<const FMesh> Clip = LoadMesh(FCacheAddress(args.clipMesh, item));

                // Only if both are valid.
                if (Source && Clip)
                {
					TSharedPtr<FMesh> Result = CreateMesh(Source->GetDataSize());

					bool bOutSuccess = false;
                    MeshClipWithMesh(Result.Get(), Source.Get(), Clip.Get(), bOutSuccess);

					Release(Clip);
					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, Source);
					}
					else
					{
						Release(Source);
						StoreMesh(item, Result);
					}
                }
                else
                {
					Release(Clip);
					StoreMesh(item, Source);
                }

                break;
            }

            default:
                check(false);
            }

            break;
        }
		case EOpType::ME_CLIPDEFORM:
		{
			OP::MeshClipDeformArgs args = Program.GetOpArgs<OP::MeshClipDeformArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				if (args.mesh)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.mesh, item),
						FScheduledOp(args.clipShape, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_CLIPDEFORM_1)

				TSharedPtr<const FMesh> BaseMesh = LoadMesh(FCacheAddress(args.mesh, item));
				TSharedPtr<const FMesh> ClipShape = LoadMesh(FCacheAddress(args.clipShape, item));

				if (BaseMesh && ClipShape)
				{
					TSharedPtr<FMesh> Result = CreateMesh(BaseMesh->GetDataSize());

					bool bRemoveIfAllVerticesCulled = args.FaceCullStrategy == EFaceCullStrategy::AllVerticesCulled;

					bool bOutSuccess = false;
					MeshClipDeform(Result.Get(), BaseMesh.Get(), ClipShape.Get(), args.clipWeightThreshold, bRemoveIfAllVerticesCulled, bOutSuccess);

					Release(ClipShape);

					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, BaseMesh);
					}
					else
					{
						Release(BaseMesh);
						StoreMesh(item, Result);
					}
				}
				else
				{
					Release(ClipShape);
					StoreMesh(item, BaseMesh);
				}

				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::ME_APPLYPOSE:
        {
			OP::MeshApplyPoseArgs args = Program.GetOpArgs<OP::MeshApplyPoseArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				if (args.base)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.base, item),
						FScheduledOp(args.pose, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
          		MUTABLE_CPUPROFILER_SCOPE(ME_APPLYPOSE_1)

                TSharedPtr<const FMesh> Base = LoadMesh(FCacheAddress(args.base, item));
                TSharedPtr<const FMesh> pPose = LoadMesh(FCacheAddress(args.pose, item));

                // Only if both are valid.
                if (Base && pPose)
                {
					TSharedPtr<FMesh> Result = CreateMesh(Base->GetSkeleton() ? Base->GetDataSize() : 0);

					bool bOutSuccess = false;
					MeshApplyPose(Result.Get(), Base.Get(), pPose.Get(), bOutSuccess);

					Release(pPose);
					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, Base);
					}
					else
					{
						Release(Base);
						StoreMesh(item, Result);
					}
                }
                else
                {
					Release(pPose);
					StoreMesh(item, Base);
                }

                break;
            }

            default:
                check(false);
            }

            break;
        }

		case EOpType::ME_BINDSHAPE:
		{
			OP::MeshBindShapeArgs Args = Program.GetOpArgs<OP::MeshBindShapeArgs>(item.At);
			const uint8* Data = Program.GetOpArgsPointer(item.At);

			switch (item.Stage)
			{
			case 0:
			{
				if (Args.mesh)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(Args.mesh, item),
						FScheduledOp(Args.shape, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_BINDSHAPE_1)
				TSharedPtr<const FMesh> BaseMesh = LoadMesh(FCacheAddress(Args.mesh, item));
				TSharedPtr<const FMesh> Shape = LoadMesh(FCacheAddress(Args.shape, item));
				
				EShapeBindingMethod BindingMethod = static_cast<EShapeBindingMethod>(Args.bindingMethod); 

				if (BindingMethod == EShapeBindingMethod::ReshapeClosestProject)
				{ 
					// Bones are stored after the args
					Data += sizeof(Args);

					// Rebuilding array of bone names ----
					int32 NumBones;
					FMemory::Memcpy(&NumBones, Data, sizeof(int32)); 
					Data += sizeof(int32);
					
					TArray<FBoneName> BonesToDeform;
					BonesToDeform.SetNumUninitialized(NumBones);
					FMemory::Memcpy(BonesToDeform.GetData(), Data, NumBones * sizeof(FBoneName));
					Data += NumBones * sizeof(FBoneName);

					int32 NumPhysicsBodies;
					FMemory::Memcpy(&NumPhysicsBodies, Data, sizeof(int32)); 
					Data += sizeof(int32);

					TArray<FBoneName> PhysicsToDeform;
					PhysicsToDeform.SetNumUninitialized(NumPhysicsBodies);
					FMemory::Memcpy(PhysicsToDeform.GetData(), Data, NumPhysicsBodies * sizeof(FBoneName));
					Data += NumPhysicsBodies * sizeof(FBoneName);

					const EMeshBindShapeFlags BindFlags = static_cast<EMeshBindShapeFlags>(Args.flags);

					FMeshBindColorChannelUsages ColorChannelUsages;
					FMemory::Memcpy(&ColorChannelUsages, &Args.ColorUsage, sizeof(ColorChannelUsages));
					static_assert(sizeof(ColorChannelUsages) == sizeof(Args.ColorUsage));

					TSharedPtr<FMesh> BindMeshResult = CreateMesh();

					bool bOutSuccess = false;
					MeshBindShapeReshape(BindMeshResult.Get(), BaseMesh.Get(), Shape.Get(), BonesToDeform, PhysicsToDeform, BindFlags, ColorChannelUsages, bOutSuccess);
				
					Release(Shape);
					// not success indicates nothing has bond so the base mesh can be reused.
					if (!bOutSuccess)
					{
						Release(BindMeshResult);
						StoreMesh(item, BaseMesh);
					}
					else
					{
						if (!EnumHasAnyFlags(BindFlags, EMeshBindShapeFlags::ReshapeVertices))
						{
							TSharedPtr<FMesh> BindMeshNoVertsResult = CloneOrTakeOver(BaseMesh);
							BindMeshNoVertsResult->AdditionalBuffers = MoveTemp(BindMeshResult->AdditionalBuffers);

							Release(BaseMesh);
							Release(BindMeshResult);
							StoreMesh(item, BindMeshNoVertsResult);
						}
						else
						{
							Release(BaseMesh);
							StoreMesh(item, BindMeshResult);
						}
					}
				}	
				else
				{
					TSharedPtr<FMesh> Result = CreateMesh(BaseMesh ? BaseMesh->GetDataSize() : 0);

					bool bOutSuccess = false;
					MeshBindShapeClipDeform(Result.Get(), BaseMesh.Get(), Shape.Get(), BindingMethod, bOutSuccess);

					Release(Shape);
					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, BaseMesh);
					}
					else
					{
						Release(BaseMesh);
						StoreMesh(item, Result);
					}
				}

				break;
			}

			default:
				check(false);
			}

			break;
		}


		case EOpType::ME_APPLYSHAPE:
		{
			OP::MeshApplyShapeArgs args = Program.GetOpArgs<OP::MeshApplyShapeArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				if (args.mesh)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.mesh, item),
						FScheduledOp(args.shape, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_APPLYSHAPE_1)
					
				TSharedPtr<const FMesh> BaseMesh = LoadMesh(FCacheAddress(args.mesh, item));
				TSharedPtr<const FMesh> Shape = LoadMesh(FCacheAddress(args.shape, item));

				const EMeshBindShapeFlags ReshapeFlags = static_cast<EMeshBindShapeFlags>(args.flags);
				const bool bReshapeVertices = EnumHasAnyFlags(ReshapeFlags, EMeshBindShapeFlags::ReshapeVertices);

				TSharedPtr<FMesh> ReshapedMeshResult = CreateMesh(BaseMesh ? BaseMesh->GetDataSize() : 0);

				bool bOutSuccess = false;
				MeshApplyShape(ReshapedMeshResult.Get(), BaseMesh.Get(), Shape.Get(), ReshapeFlags, bOutSuccess);

				Release(Shape);
				
				if (!bOutSuccess)
				{
					Release(ReshapedMeshResult);
					StoreMesh(item, BaseMesh);
				}
				else
				{
					if (!bReshapeVertices)
					{
						// Clone without Skeleton, Physics or Poses 
						EMeshCopyFlags CopyFlags = ~(
							EMeshCopyFlags::WithSkeleton |
							EMeshCopyFlags::WithPhysicsBody |
							EMeshCopyFlags::WithAdditionalPhysics |
							EMeshCopyFlags::WithPoses);

						TSharedPtr<FMesh> NoVerticesReshpedMesh = CloneOrTakeOver(BaseMesh);

						NoVerticesReshpedMesh->SetSkeleton(ReshapedMeshResult->GetSkeleton());
						NoVerticesReshpedMesh->SetPhysicsBody(ReshapedMeshResult->GetPhysicsBody());
						NoVerticesReshpedMesh->AdditionalPhysicsBodies = ReshapedMeshResult->AdditionalPhysicsBodies;
						NoVerticesReshpedMesh->BonePoses = ReshapedMeshResult->BonePoses;

						Release(BaseMesh);
						Release(ReshapedMeshResult);
						StoreMesh(item, NoVerticesReshpedMesh);
					}
					else
					{
						Release(BaseMesh);
						StoreMesh(item, ReshapedMeshResult);
					}
				}
				break;
			}

			default:
				check(false);
			}

			break;
		}

		case EOpType::ME_MORPHRESHAPE:
		{
			OP::MeshMorphReshapeArgs Args = Program.GetOpArgs<OP::MeshMorphReshapeArgs>(item.At);
			switch(item.Stage)
			{
			case 0:
			{
				if (Args.Morph)
				{
					AddOp(FScheduledOp(item.At, item, 1), 
						FScheduledOp(Args.Morph, item),
						FScheduledOp(Args.Reshape, item));
				}
				else 
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_MORPHRESHAPE_1)
					
				TSharedPtr<const FMesh> MorphedMesh = LoadMesh(FCacheAddress(Args.Morph, item));
				TSharedPtr<const FMesh> ReshapeMesh = LoadMesh(FCacheAddress(Args.Reshape, item));

				if (ReshapeMesh && MorphedMesh)
				{
					// Copy without Skeleton, Physics or Poses 
					EMeshCopyFlags CopyFlags = ~(
							EMeshCopyFlags::WithSkeleton    | 
							EMeshCopyFlags::WithPhysicsBody | 
							EMeshCopyFlags::WithPoses);

					TSharedPtr<FMesh> Result = CreateMesh(MorphedMesh->GetDataSize());
					Result->CopyFrom(*MorphedMesh, CopyFlags);

					Result->SetSkeleton(ReshapeMesh->GetSkeleton());
					Result->SetPhysicsBody(ReshapeMesh->GetPhysicsBody());
					Result->BonePoses = ReshapeMesh->BonePoses;

					Release(MorphedMesh);
					Release(ReshapeMesh);
					StoreMesh(item, Result);
				}
				else
				{
					StoreMesh(item, MorphedMesh);
				}

				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::ME_SETSKELETON:
        {
			OP::MeshSetSkeletonArgs args = Program.GetOpArgs<OP::MeshSetSkeletonArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				if (args.source)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.source, item),
						FScheduledOp(args.skeleton, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(ME_SETSKELETON_1)
            		
                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source, item));
                TSharedPtr<const FMesh> Skeleton = LoadMesh(FCacheAddress(args.skeleton, item));

                // Only if both are valid.
                if (Source && Skeleton)
                {
                    if ( Source->GetSkeleton()
                         &&
                         Source->GetSkeleton()->GetBoneCount() > 0 )
                    {
                        // For some reason we already have bone data, so we can't just overwrite it
                        // or the skinning may break. This may happen because of a problem in the
                        // optimiser that needs investigation.
                        // \TODO Be defensive, for now.
                        UE_LOG(LogMutableCore, Warning, TEXT("Performing a MeshRemapSkeleton, instead of MeshSetSkeletonData because source mesh already has some skeleton."));

						TSharedPtr<FMesh> Result = CreateMesh(Source->GetDataSize());

						bool bOutSuccess = false;
                        MeshRemapSkeleton(Result.Get(), Source.Get(), Skeleton->GetSkeleton(), bOutSuccess);

						Release(Skeleton);

                        if (!bOutSuccess)
                        {
							Release(Result);
							StoreMesh(item, Source);
                        }
						else
						{
							//Result->GetPrivate()->CheckIntegrity();
							Release(Source);
							StoreMesh(item, Result);
						}
                    }
                    else
                    {
						TSharedPtr<FMesh> Result = CloneOrTakeOver(Source);

                        Result->SetSkeleton(Skeleton->GetSkeleton());

						//Result->GetPrivate()->CheckIntegrity();
						Release(Skeleton);
						StoreMesh(item, Result);
                    }
                }
                else
                {
					Release(Skeleton);
					StoreMesh(item, Source);
                }

                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_REMOVEMASK:
        {
       		MUTABLE_CPUPROFILER_SCOPE(ME_REMOVEMASK)
        		
            // Decode op
            // TODO: Partial decode for each stage
            const uint8* data = Program.GetOpArgsPointer(item.At);

            OP::ADDRESS source;
            FMemory::Memcpy(&source,data,sizeof(OP::ADDRESS)); 
			data += sizeof(OP::ADDRESS);

			EFaceCullStrategy FaceCullStrategy;
			FMemory::Memcpy(&FaceCullStrategy, data, sizeof(EFaceCullStrategy));
			data += sizeof(EFaceCullStrategy);

            TArray<FScheduledOp> conditions;
			TArray<OP::ADDRESS> masks;

            uint16 removes;
			FMemory::Memcpy(&removes,data,sizeof(uint16)); 
			data += sizeof(uint16);

            for( uint16 r=0; r<removes; ++r)
            {
                OP::ADDRESS condition;
				FMemory::Memcpy(&condition,data,sizeof(OP::ADDRESS)); 
				data += sizeof(OP::ADDRESS);
                
				conditions.Emplace(condition, item);

                OP::ADDRESS mask;
				FMemory::Memcpy(&mask,data,sizeof(OP::ADDRESS)); 
				data += sizeof(OP::ADDRESS);

                masks.Add(mask);
            }


            // Schedule next stages
            switch (item.Stage)
            {
            case 0:
			{
				if (source)
				{
					// Request the conditions
					AddOp(FScheduledOp(item.At, item, 1), conditions);
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
        		MUTABLE_CPUPROFILER_SCOPE(ME_REMOVEMASK_1)

                // Request the source and the necessary masks
                // \todo: store condition values in heap?
                TArray<FScheduledOp> deps;
                deps.Emplace( source, item );
                for( int32 r=0; source && r<conditions.Num(); ++r )
                {
                    // If there is no expression, we'll assume true.
                    bool value = true;
                    if (conditions[r].At)
                    {
                        value = LoadBool(FCacheAddress(conditions[r].At, item));
                    }

                    if (value)
                    {
                        deps.Emplace(masks[r], item);
                    }
                }

                if (source)
                {
					AddOp(FScheduledOp(item.At, item, 2), deps);
				}
                break;
            }

            case 2:
            {
            	MUTABLE_CPUPROFILER_SCOPE(ME_REMOVEMASK_2)
            	
                // \todo: single remove operation with all masks?
                TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(source, item));

				if (Source)
				{
					TSharedPtr<FMesh> Result = CreateMesh(Source->GetDataSize());
					Result->CopyFrom(*Source);

					Release(Source);

					for (int32 r = 0; r < conditions.Num(); ++r)
					{
						// If there is no expression, we'll assume true.
						bool value = true;
						if (conditions[r].At)
						{
							value = LoadBool(FCacheAddress(conditions[r].At, item));
						}

						if (value)
						{
							TSharedPtr<const FMesh> Mask = LoadMesh(FCacheAddress(masks[r], item));
							if (Mask)
							{
								//MeshRemoveMask will make a copy of Result, try to make room for it. 
								TSharedPtr<FMesh> IterResult = CreateMesh(Result->GetDataSize());

								bool bOutSuccess = false;
								bool bRemoveIfAllVerticesCulled = FaceCullStrategy == EFaceCullStrategy::AllVerticesCulled;
								MeshRemoveMask(IterResult.Get(), Result.Get(), Mask.Get(), bRemoveIfAllVerticesCulled, bOutSuccess);

								Release(Mask);

								if (!bOutSuccess)
								{
									Release(IterResult);
								}
								else
								{
									Swap(Result, IterResult);
									Release(IterResult);
								}
							}
						}
					}

					StoreMesh(item, Result);
				}
				else
				{
					StoreMesh(item, nullptr);
				}

                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::ME_ADDTAGS:
		{
			MUTABLE_CPUPROFILER_SCOPE(ME_ADDTAGS)

			// Decode op
			// TODO: Partial decode for each stage
			const uint8* Data = Program.GetOpArgsPointer(item.At);

			OP::ADDRESS Source;
			FMemory::Memcpy(&Source, Data, sizeof(OP::ADDRESS));
			Data += sizeof(OP::ADDRESS);

			// Schedule next stages
			switch (item.Stage)
			{
			case 0:
			{
				if (Source)
				{
					// Request the source
					AddOp(FScheduledOp(item.At, item, 1), FScheduledOp(Source, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}

			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_ADDTAGS_2)

				TSharedPtr<const FMesh> SourceMesh = LoadMesh(FCacheAddress(Source, item));

				if (!SourceMesh)
				{
					StoreMesh(item, nullptr);
				}
				else
				{
					TSharedPtr<FMesh> Result = CloneOrTakeOver(SourceMesh);

					// Decode the tags
					uint16 TagCount;
					FMemory::Memcpy(&TagCount, Data, sizeof(uint16));
					Data += sizeof(uint16);

					int32 FirstMeshTagIndex = Result->Tags.Num();
					Result->Tags.SetNum(FirstMeshTagIndex+TagCount);
					for (uint16 TagIndex = 0; TagIndex < TagCount; ++TagIndex)
					{
						OP::ADDRESS TagConstant;
						FMemory::Memcpy(&TagConstant, Data, sizeof(OP::ADDRESS));
						Data += sizeof(OP::ADDRESS);

						check(TagConstant < (uint32)pModel->GetPrivate()->Program.ConstantStrings.Num());
						const FString& Name = Program.ConstantStrings[TagConstant];
						Result->Tags[FirstMeshTagIndex+TagIndex] = Name;
					}

					StoreMesh(item, Result);
				}

				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::ME_PROJECT:
        {
			OP::MeshProjectArgs args = Program.GetOpArgs<OP::MeshProjectArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
			{
				if (args.mesh)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.mesh, item),
						FScheduledOp(args.projector, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
            case 1:
            {
				MUTABLE_CPUPROFILER_SCOPE(ME_PROJECT_1)

                TSharedPtr<const FMesh> Mesh = LoadMesh(FCacheAddress(args.mesh,item));
                const FProjector Projector = LoadProjector(FCacheAddress(args.projector, item));

                // Only if both are valid.
                if (Mesh && Mesh->GetVertexBuffers().GetBufferCount() > 0)
                {
					TSharedPtr<FMesh> Result = CreateMesh();

					bool bOutSuccess = false;
					MeshProject(Result.Get(), Mesh.Get(), Projector, bOutSuccess);

					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, Mesh);
					}
					else
					{	
//						Result->GetPrivate()->CheckIntegrity();
						Release(Mesh);
						StoreMesh(item, Result);
					}
                }
				else
				{
					Release(Mesh);
					StoreMesh(item, nullptr);
				}

                break;
            }

            default:
                check(false);
            }

            break;
        }

		case EOpType::ME_OPTIMIZESKINNING:
		{
			OP::MeshOptimizeSkinningArgs args = Program.GetOpArgs<OP::MeshOptimizeSkinningArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				if (args.source)
				{
					AddOp(FScheduledOp(item.At, item, 1), FScheduledOp(args.source, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_OPTIMIZESKINNING_1)

				TSharedPtr<const FMesh> Source = LoadMesh(FCacheAddress(args.source, item));

				if (Source && Source->IsReference())
				{
					StoreMesh(item, Source);
				}

				TSharedPtr<FMesh> Result = CreateMesh();

				bool bOutSuccess = false;
				MeshOptimizeSkinning(Result.Get(), Source.Get(), bOutSuccess);

				if (!bOutSuccess)
				{
					Release(Result);
					StoreMesh(item, Source);
				}
				else
				{
					Release(Source);
					StoreMesh(item, Result);
				}

				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::ME_TRANSFORMWITHMESH:
		{
			OP::MeshTransformWithinMeshArgs args = Program.GetOpArgs<OP::MeshTransformWithinMeshArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				if (args.sourceMesh)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.sourceMesh, item),
						FScheduledOp(args.boundingMesh, item),
						FScheduledOp(args.matrix, item));
				}
				else
				{
					StoreMesh(item, nullptr);
				}
				break;
			}
			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(ME_TRANSFORMWITHMESH_1)
            
				TSharedPtr<const FMesh> SourceMesh = LoadMesh(FCacheAddress(args.sourceMesh,item));
				TSharedPtr<const FMesh> BoundingMesh = LoadMesh(FCacheAddress(args.boundingMesh, item));
				const FMatrix44f& Transform = LoadMatrix(FCacheAddress(args.matrix, item));

				if (SourceMesh)
				{
					TSharedPtr<FMesh> Result = CreateMesh(SourceMesh->GetDataSize());

					bool bOutSuccess = false;
					MeshTransformWithMesh(Result.Get(), SourceMesh.Get(), BoundingMesh.Get(), Transform, bOutSuccess);
					Release(BoundingMesh);

					if (!bOutSuccess)
					{
						Release(Result);
						StoreMesh(item, SourceMesh);
					}
					else
					{
						Release(SourceMesh);
						StoreMesh(item, Result);
					}
				}
				else
				{
					Release(BoundingMesh);
					StoreMesh(item, SourceMesh);
				}
				break;
			}

			default:
				check(false);
			}
			break;
		}

        default:
            if (type!=EOpType::NONE)
            {
                // Operation not implemented
                check( false );
            }
            break;
        }
    }

    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Image(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
		MUTABLE_CPUPROFILER_SCOPE(RunCode_Image);

		FImageOperator ImOp = MakeImageOperator(this);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
		switch (type)
        {

        case EOpType::IM_LAYERCOLOUR:
        {
			OP::ImageLayerColourArgs args = Program.GetOpArgs<OP::ImageLayerColourArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.base, item),
                           FScheduledOp::FromOpAndOptions( args.colour, item, 0),
                           FScheduledOp( args.mask, item) );
                break;

            case 1:
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
				break;

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_LAYER:
        {
			OP::ImageLayerArgs args = Program.GetOpArgs<OP::ImageLayerArgs>(item.At);

			if (ExecutionStrategy == EExecutionStrategy::MinimizeMemory)
			{
				switch (item.Stage)
				{
				case 0:
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.base, item));
					break;

				case 1:
					// Request the rest of the data.
					AddOp(FScheduledOp(item.At, item, 2),
						FScheduledOp(args.blended, item),
						FScheduledOp(args.mask, item));
					break;

				case 2:
					// This has been moved to a task. It should have been intercepted in IssueOp.
					check(false);
					break;

				default:
					check(false);
				}
			}
			else
			{
				switch (item.Stage)
				{
				case 0:
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp(args.base, item),
						FScheduledOp(args.blended, item),
						FScheduledOp(args.mask, item));
					break;

				case 1:
					// This has been moved to a task. It should have been intercepted in IssueOp.
					check(false);
					break;

				default:
					check(false);
				}
			}

            break;
        }

        case EOpType::IM_MULTILAYER:
        {
			OP::ImageMultiLayerArgs args = Program.GetOpArgs<OP::ImageMultiLayerArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                       FScheduledOp( args.rangeSize, item ),
					   FScheduledOp(args.base, item));
                break;

            case 1:
            {
           		MUTABLE_CPUPROFILER_SCOPE(IM_MULTILAYER_1)
            		
                // We now know the number of iterations
                int32 Iterations = 0;
                if (args.rangeSize)
                {
                    FCacheAddress RangeAddress(args.rangeSize,item);

                    // We support both integers and scalars here, which is not common.
                    // \todo: review if this is necessary or we can enforce it at compile time.
                    DATATYPE RangeSizeType = GetOpDataType( pModel->GetPrivate()->Program.GetOpType(args.rangeSize) );
                    if (RangeSizeType == DT_INT)
                    {
						Iterations = LoadInt(RangeAddress);
                    }
                    else if (RangeSizeType == DT_SCALAR)
                    {
						Iterations = int32( LoadScalar(RangeAddress) );
                    }
                }

				TSharedPtr<const FImage> Base = LoadImage(FCacheAddress(args.base, item));

				if (Iterations <= 0)
				{
					// There are no layers: return the base
					StoreImage(item, Base);
				}
				else
				{
					// Store the base
					TSharedPtr<FImage> New = CloneOrTakeOver(Base);
					EImageFormat InitialBaseFormat = New->GetFormat();

					// Reset relevancy map.
					New->Flags &= ~FImage::EImageFlags::IF_HAS_RELEVANCY_MAP;

					// This shouldn't happen in optimised models, but it could happen in editors, etc.
					// \todo: raise a performance warning?
					EImageFormat BaseFormat = GetUncompressedFormat(New->GetFormat());
					if (New->GetFormat() != BaseFormat)
					{
						TSharedPtr<FImage> Formatted = CreateImage( New->GetSizeX(), New->GetSizeY(), New->GetLODCount(), BaseFormat, EInitializationType::NotInitialized );

						bool bSuccess = false;
						ImOp.ImagePixelFormat(bSuccess, Settings.ImageCompressionQuality, Formatted.Get(), New.Get());
						check(bSuccess); // Decompression cannot fail

						Release(New);
						New = Formatted;
					}

					FScheduledOpData Data;
					Data.Resource = New;
					Data.MultiLayer.Iterations = Iterations;
					Data.MultiLayer.OriginalBaseFormat = InitialBaseFormat;
					Data.MultiLayer.bBlendOnlyOneMip = false;
					int32 DataPos = HeapData.Add(Data);

					// Request the first layer
					int32 CurrentIteration = 0;
					FScheduledOp ItemCopy = item;
					ExecutionIndex Index = GetMemory().GetRangeIndex(item.ExecutionIndex);
					Index.SetFromModelRangeIndex(args.rangeId, CurrentIteration);
					ItemCopy.ExecutionIndex = GetMemory().GetRangeIndexIndex(Index);
					AddOp(FScheduledOp(item.At, item, 2, DataPos), FScheduledOp(args.base, item), FScheduledOp(args.blended, ItemCopy), FScheduledOp(args.mask, ItemCopy));
				}

                break;
            }

            default:
            {
            	MUTABLE_CPUPROFILER_SCOPE(IM_MULTILAYER_default)

				FScheduledOpData& Data = HeapData[item.CustomState];

				int32 Iterations = Data.MultiLayer.Iterations;
				int32 CurrentIteration = item.Stage - 2;
				check(CurrentIteration >= 0 && CurrentIteration < 120);

				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("Layer %d of %d"), CurrentIteration, Iterations));

				// Process the current layer

				TSharedPtr<FImage> Base = StaticCastSharedPtr<FImage>(ConstCastSharedPtr<FResource>(Data.Resource));
 
                FScheduledOp itemCopy = item;
                ExecutionIndex index = GetMemory().GetRangeIndex( item.ExecutionIndex );
				
                {
                    index.SetFromModelRangeIndex( args.rangeId, CurrentIteration);
                    itemCopy.ExecutionIndex = GetMemory().GetRangeIndexIndex(index);
					itemCopy.CustomState = 0;

                    TSharedPtr<const FImage> Blended = LoadImage( FCacheAddress(args.blended,itemCopy) );

                    // This shouldn't happen in optimised models, but it could happen in editors, etc.
                    // \todo: raise a performance warning?
                    if (Blended && Blended->GetFormat()!=Base->GetFormat() )
                    {
						MUTABLE_CPUPROFILER_SCOPE(ImageResize_BlendedReformat);

						TSharedPtr<FImage> Formatted = CreateImage(Blended->GetSizeX(), Blended->GetSizeY(), Blended->GetLODCount(), Base->GetFormat(), EInitializationType::NotInitialized);

						bool bSuccess = false;
						ImOp.ImagePixelFormat(bSuccess, Settings.ImageCompressionQuality, Formatted.Get(), Blended.Get());
						check(bSuccess);

						Release(Blended);
						Blended = Formatted;
                    }

					// TODO: This shouldn't happen, but be defensive.
					FImageSize ResultSize = Base->GetSize();
					if (Blended && Blended->GetSize() != ResultSize)
					{
						MUTABLE_CPUPROFILER_SCOPE(ImageResize_BlendedFixForMultilayer);

						TSharedPtr<FImage> Resized = CreateImage(ResultSize[0], ResultSize[1], Blended->GetLODCount(), Blended->GetFormat(), EInitializationType::NotInitialized);
						ImOp.ImageResizeLinear(Resized.Get(), 0, Blended.Get());
						Release(Blended);
						Blended = Resized;
					}

					if (Blended->GetLODCount() < Base->GetLODCount())
					{
						Data.MultiLayer.bBlendOnlyOneMip = true;
					}

					bool bApplyColorBlendToAlpha = false;

					bool bDone = false;

					// This becomes true if we need to update the mips of the resulting image
					// This could happen in the base image has mips, but one of the blended one doesn't.
					bool bBlendOnlyOneMip = Data.MultiLayer.bBlendOnlyOneMip;
					bool bUseBlendSourceFromBlendAlpha = false; // (Args.flags& OP::ImageLayerArgs::F_BLENDED_RGB_FROM_ALPHA) != 0;

					if (!args.mask && args.bUseMaskFromBlended
						&&
						args.blendType == uint8(EBlendType::BT_BLEND)
						&&
						args.blendTypeAlpha == uint8(EBlendType::BT_LIGHTEN) )
					{
						// This is a frequent critical-path case because of multilayer projectors.
						bDone = true;
					
						constexpr bool bUseVectorImpl = false;
						if constexpr (bUseVectorImpl)
						{
							BufferLayerCompositeVector<VectorBlendChannelMasked, VectorLightenChannel, false>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, args.BlendAlphaSourceChannel);
						}
						else
						{
							BufferLayerComposite<BlendChannelMasked, LightenChannel, false>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, args.BlendAlphaSourceChannel);
						}
					}

                    if (!bDone && args.mask)
                    {
                        TSharedPtr<const FImage> Mask = LoadImage( FCacheAddress(args.mask,itemCopy) );

						// TODO: This shouldn't happen, but be defensive.
						if (Mask && Mask->GetSize() != ResultSize)
						{
							MUTABLE_CPUPROFILER_SCOPE(ImageResize_MaskFixForMultilayer);

							TSharedPtr<FImage> Resized = CreateImage(ResultSize[0], ResultSize[1], Mask->GetLODCount(), Mask->GetFormat(), EInitializationType::NotInitialized);
							ImOp.ImageResizeLinear(Resized.Get(), 0, Mask.Get());
							Release(Mask);
							Mask = Resized;
						}

						// Not implemented yet
						check(!bUseBlendSourceFromBlendAlpha);

                        switch (EBlendType(args.blendType))
                        {
						case EBlendType::BT_NORMAL_COMBINE: check(false); break;
                        case EBlendType::BT_SOFTLIGHT: BufferLayer<SoftLightChannelMasked, SoftLightChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_HARDLIGHT: BufferLayer<HardLightChannelMasked, HardLightChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_BURN: BufferLayer<BurnChannelMasked, BurnChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_DODGE: BufferLayer<DodgeChannelMasked, DodgeChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_SCREEN: BufferLayer<ScreenChannelMasked, ScreenChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_OVERLAY: BufferLayer<OverlayChannelMasked, OverlayChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_LIGHTEN: BufferLayer<LightenChannelMasked, LightenChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_MULTIPLY: BufferLayer<MultiplyChannelMasked, MultiplyChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        case EBlendType::BT_BLEND: BufferLayer<BlendChannelMasked, BlendChannel, false>(Base.Get(), Base.Get(), Mask.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
                        default: check(false);
                        }

						Release(Mask);
                    }
					else if (!bDone && args.bUseMaskFromBlended)
					{
						// Not implemented yet
						check(!bUseBlendSourceFromBlendAlpha);

						switch (EBlendType(args.blendType))
						{
						case EBlendType::BT_NORMAL_COMBINE: check(false); break;
						case EBlendType::BT_SOFTLIGHT: BufferLayerEmbeddedMask<SoftLightChannelMasked, SoftLightChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_HARDLIGHT: BufferLayerEmbeddedMask<HardLightChannelMasked, HardLightChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_BURN: BufferLayerEmbeddedMask<BurnChannelMasked, BurnChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_DODGE: BufferLayerEmbeddedMask<DodgeChannelMasked, DodgeChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_SCREEN: BufferLayerEmbeddedMask<ScreenChannelMasked, ScreenChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_OVERLAY: BufferLayerEmbeddedMask<OverlayChannelMasked, OverlayChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_LIGHTEN: BufferLayerEmbeddedMask<LightenChannelMasked, LightenChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_MULTIPLY: BufferLayerEmbeddedMask<MultiplyChannelMasked, MultiplyChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						case EBlendType::BT_BLEND: BufferLayerEmbeddedMask<BlendChannelMasked, BlendChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip); break;
						default: check(false);
						}
					}
                    else if (!bDone)
                    {
                        switch (EBlendType(args.blendType))
                        {
						case EBlendType::BT_NORMAL_COMBINE: check(false); break;
                        case EBlendType::BT_SOFTLIGHT: BufferLayer<SoftLightChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_HARDLIGHT: BufferLayer<HardLightChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_BURN: BufferLayer<BurnChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_DODGE: BufferLayer<DodgeChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_SCREEN: BufferLayer<ScreenChannel, false>(Base.Get(), Base.Get(),  Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_OVERLAY: BufferLayer<OverlayChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_LIGHTEN: BufferLayer<LightenChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_MULTIPLY: BufferLayer<MultiplyChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        case EBlendType::BT_BLEND: BufferLayer<BlendChannel, false>(Base.Get(), Base.Get(), Blended.Get(), bApplyColorBlendToAlpha, bBlendOnlyOneMip, bUseBlendSourceFromBlendAlpha); break;
                        default: check(false);
                        }
                    }

					// Apply the separate blend operation for alpha
					if (!bDone && !bApplyColorBlendToAlpha && args.blendTypeAlpha != uint8(EBlendType::BT_NONE) )
					{
						// Separate alpha operation ignores the mask.
						switch (EBlendType(args.blendTypeAlpha))
						{
						case EBlendType::BT_SOFTLIGHT: BufferLayerInPlace<SoftLightChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_HARDLIGHT: BufferLayerInPlace<HardLightChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_BURN: BufferLayerInPlace<BurnChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_DODGE: BufferLayerInPlace<DodgeChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_SCREEN: BufferLayerInPlace<ScreenChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_OVERLAY: BufferLayerInPlace<OverlayChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_LIGHTEN: BufferLayerInPlace<LightenChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_MULTIPLY: BufferLayerInPlace<MultiplyChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						case EBlendType::BT_BLEND: BufferLayerInPlace<BlendChannel, false, 1>(Base.Get(), Blended.Get(), bBlendOnlyOneMip, 3, args.BlendAlphaSourceChannel); break;
						default: check(false);
						}
					}

					Release(Blended);
				}

				// Are we done?
				if (CurrentIteration + 1 == Iterations)
				{
					if (Data.MultiLayer.bBlendOnlyOneMip)
					{
						MUTABLE_CPUPROFILER_SCOPE(ImageLayer_MipFix);
						FMipmapGenerationSettings DummyMipSettings{};
						ImageMipmapInPlace(Settings.ImageCompressionQuality, Base.Get(), DummyMipSettings);
					}

					// TODO: Reconvert to OriginalBaseFormat if necessary?

					Data.Resource = nullptr;
					StoreImage(item, Base);
					break;
				}
				else
				{
					// Request a new layer
					++CurrentIteration;
					FScheduledOp ItemCopy = item;
					ExecutionIndex Index = GetMemory().GetRangeIndex(item.ExecutionIndex);
					Index.SetFromModelRangeIndex(args.rangeId, CurrentIteration);
					ItemCopy.ExecutionIndex = GetMemory().GetRangeIndexIndex(Index);
					AddOp(FScheduledOp(item.At, item, 2+CurrentIteration, item.CustomState), FScheduledOp(args.blended, ItemCopy), FScheduledOp(args.mask, ItemCopy));

				}

                break;
            }

            } // switch stage

            break;
        }

		case EOpType::IM_NORMALCOMPOSITE:
		{
			OP::ImageNormalCompositeArgs args = Program.GetOpArgs<OP::ImageNormalCompositeArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
				if (args.base && args.normal)
				{
					AddOp(FScheduledOp(item.At, item, 1),
							FScheduledOp(args.base, item),
							FScheduledOp(args.normal, item));
				}
				else
				{
					StoreImage(item, nullptr);
				}
				break;

			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(IM_NORMALCOMPOSITE_1)

				TSharedPtr<const FImage> Base = LoadImage(FCacheAddress(args.base, item));
				TSharedPtr<const FImage> Normal = LoadImage(FCacheAddress(args.normal, item));

				if (Normal->GetLODCount() < Base->GetLODCount())
				{
					MUTABLE_CPUPROFILER_SCOPE(ImageNormalComposite_EmergencyFix);

					int32 StartLevel = Normal->GetLODCount() - 1;
					int32 LevelCount = Base->GetLODCount();
					
					TSharedPtr<FImage> NormalFix = CloneOrTakeOver(Normal);

					FMipmapGenerationSettings MipSettings{};
					ImOp.ImageMipmap(Settings.ImageCompressionQuality, NormalFix.Get(), NormalFix.Get(), StartLevel, LevelCount, MipSettings);

					Normal = NormalFix;
				}


                TSharedPtr<FImage> Result = CreateImage(Base->GetSizeX(), Base->GetSizeY(), Base->GetLODCount(), Base->GetFormat(), EInitializationType::NotInitialized);
				ImageNormalComposite(Result.Get(), Base.Get(), Normal.Get(), args.mode, args.power);

				Release(Base);
				Release(Normal);
				StoreImage(item, Result);
				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::IM_PIXELFORMAT:
        {
			OP::ImagePixelFormatArgs args = Program.GetOpArgs<OP::ImagePixelFormatArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.source, item) );
                break;

            case 1:
            {
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
				break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_MIPMAP:
        {
			OP::ImageMipmapArgs args = Program.GetOpArgs<OP::ImageMipmapArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
				AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.source, item) );
                break;

            case 1:
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
				break;

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_RESIZE:
        {
			OP::ImageResizeArgs args = Program.GetOpArgs<OP::ImageResizeArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.source, item) );
                break;

            case 1:
            {
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_RESIZELIKE:
        {
			OP::ImageResizeLikeArgs args = Program.GetOpArgs<OP::ImageResizeLikeArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp(FScheduledOp(item.At, item, 1),
                      	FScheduledOp(args.source, item),
                        FScheduledOp(args.sizeSource, item));
                break;

            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(IM_RESIZELIKE_1)
            	
                TSharedPtr<const FImage> Base = LoadImage( FCacheAddress(args.source,item) );
                TSharedPtr<const FImage> SizeBase = LoadImage( FCacheAddress(args.sizeSource,item) );
				FImageSize DestSize = SizeBase->GetSize();
				Release(SizeBase);

                if (Base->GetSize() != DestSize)
                {
					int32 BaseLODCount = Base->GetLODCount();
					TSharedPtr<FImage> Result = CreateImage(DestSize[0], DestSize[1], BaseLODCount, Base->GetFormat(), EInitializationType::NotInitialized);
					ImOp.ImageResizeLinear(Result.Get(), Settings.ImageCompressionQuality, Base.Get());
					Release(Base);

                    // If the source image had mips, generate them as well for the resized image.
                    // This shouldn't happen often since "ResizeLike" should be usually optimised out
                    // during model compilation. The mipmap generation below is not very precise with
                    // the number of mips that are needed and will probably generate too many
                    bool bSourceHasMips = BaseLODCount > 1;
                    
					if (bSourceHasMips)
                    {
						int32 LevelCount = FImage::GetMipmapCount(Result->GetSizeX(), Result->GetSizeY());	
						Result->DataStorage.SetNumLODs(LevelCount);

						FMipmapGenerationSettings MipSettings{};
						ImOp.ImageMipmap(Settings.ImageCompressionQuality, Result.Get(), Result.Get(), 0, LevelCount, MipSettings);
                    }				

					StoreImage(item, Result);
				}
                else
                {
					StoreImage(item, Base);
				}
				
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_RESIZEREL:
        {
			OP::ImageResizeRelArgs args = Program.GetOpArgs<OP::ImageResizeRelArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.source, item) );
                break;

            case 1:
            {
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
            }

            default:
                check(false);
            }


            break;
        }
        case EOpType::IM_BLANKLAYOUT:
        {
			OP::ImageBlankLayoutArgs Args = Program.GetOpArgs<OP::ImageBlankLayoutArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1), FScheduledOp::FromOpAndOptions(Args.layout, item, 0));
                break;

            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(IM_BLANKLAYOUT_1)
            		
                TSharedPtr<const FLayout> pLayout = LoadLayout(FScheduledOp::FromOpAndOptions(Args.layout, item, 0));

                FIntPoint SizeInBlocks = pLayout->GetGridSize();

				FIntPoint BlockSizeInPixels(Args.blockSize[0], Args.blockSize[1]);

				// Image size if we don't skip any mipmap
				FIntPoint FullImageSizeInPixels = SizeInBlocks * BlockSizeInPixels;
				int32 FullImageMipCount = FImage::GetMipmapCount(FullImageSizeInPixels.X, FullImageSizeInPixels.Y);

				FIntPoint ImageSizeInPixels = FullImageSizeInPixels;
				int32 MipsToSkip = item.ExecutionOptions;
				MipsToSkip = FMath::Min(MipsToSkip, FullImageMipCount);
				if (MipsToSkip > 0)
				{
					//FIntPoint ReducedBlockSizeInPixels;

					// This method tries to reduce only the block size, but it fails if the image is still too big
					// If we want to generate only a subset of mipmaps, reduce the layout block size accordingly.
					//ReducedBlockSizeInPixels.X = BlockSizeInPixels.X >> MipsToSkip;
					//ReducedBlockSizeInPixels.Y = BlockSizeInPixels.Y >> MipsToSkip;
					//const FImageFormatData& FormatData = GetImageFormatData((EImageFormat)args.format);
					//int32 MinBlockSize = FMath::Max(FormatData.PixelsPerBlockX, FormatData.PixelsPerBlockY);
					//ReducedBlockSizeInPixels.X = FMath::Max<int32>(ReducedBlockSizeInPixels.X, FormatData.PixelsPerBlockX);
					//ReducedBlockSizeInPixels.Y = FMath::Max<int32>(ReducedBlockSizeInPixels.Y, FormatData.PixelsPerBlockY);
					//FIntPoint ReducedImageSizeInPixels = SizeInBlocks * ReducedBlockSizeInPixels;

					// This method simply reduces the size and assumes all the other operations will handle degeenrate cases.
					ImageSizeInPixels = FullImageSizeInPixels / (1 << MipsToSkip);
					
					//if (ReducedImageSizeInPixels!= ImageSizeInPixels)
					//{
					//	check(false);
					//}
				}

                int32 MipsToGenerate = 1;
                if (Args.generateMipmaps)
                {
                    if (Args.mipmapCount == 0)
                    {
						MipsToGenerate = FImage::GetMipmapCount(ImageSizeInPixels.X, ImageSizeInPixels.Y);
                    }
                    else
                    {
						MipsToGenerate = FMath::Max(Args.mipmapCount - MipsToSkip, 1);
                    }
                }

				// It needs to be initialized in case it has gaps.
                TSharedPtr<FImage> New = CreateImage(ImageSizeInPixels.X, ImageSizeInPixels.Y, MipsToGenerate, EImageFormat(Args.format), EInitializationType::Black );
                StoreImage(item, New);
                break;
            }

            default:
                check(false);
            }


            break;
        }

        case EOpType::IM_COMPOSE:
        {
			OP::ImageComposeArgs Args = Program.GetOpArgs<OP::ImageComposeArgs>(item.At);

			if (ExecutionStrategy == EExecutionStrategy::MinimizeMemory)
			{
            	switch (item.Stage)
				{
				case 0:
					AddOp(FScheduledOp(item.At, item, 1), FScheduledOp::FromOpAndOptions(Args.layout, item, 0));
					break;
				case 1:
				{
					TSharedPtr<const FLayout> ComposeLayout = 
							LoadLayout(FCacheAddress(Args.layout, FScheduledOp::FromOpAndOptions(Args.layout, item, 0)));

					FScheduledOpData Data;
					Data.Resource = ComposeLayout;
					int32 DataPos = HeapData.Add(Data);

					int32 RelBlockIndex = ComposeLayout->FindBlock(Args.BlockId);

					if (RelBlockIndex >= 0)
					{
						AddOp(FScheduledOp(item.At, item, 2, DataPos), FScheduledOp(Args.base, item));
					}
					else
					{
						// Jump directly to stage 3, no need to load mask or blockImage.
						AddOp(FScheduledOp(item.At, item, 3, DataPos), FScheduledOp(Args.base, item));
					}

					break;
				}
				case 2:
				{
					AddOp(FScheduledOp(item.At, item, 3, item.CustomState),
						  FScheduledOp(Args.blockImage, item),
						  FScheduledOp(Args.mask, item));
					break;
				}

				case 3:
					// This has been moved to a task. It should have been intercepted in IssueOp.
					check(false);
					break;

				default:
					check(false);
				}
			}
			else
			{
            	switch (item.Stage)
				{
				case 0:
					AddOp(FScheduledOp(item.At, item, 1), FScheduledOp::FromOpAndOptions(Args.layout, item, 0));
					break;

				case 1:
				{	
					TSharedPtr<const FLayout> ComposeLayout = 
							LoadLayout(FCacheAddress(Args.layout, FScheduledOp::FromOpAndOptions(Args.layout, item, 0)));

					FScheduledOpData Data;
					Data.Resource = ComposeLayout;
					int32 DataPos = HeapData.Add(Data);

					int32 RelBlockIndex = ComposeLayout->FindBlock(Args.BlockId);
					if (RelBlockIndex >= 0)
					{
						AddOp(FScheduledOp(item.At, item, 2, DataPos),
							  FScheduledOp(Args.base, item),
							  FScheduledOp(Args.blockImage, item),
							  FScheduledOp(Args.mask, item));
					}
					else
					{
						AddOp(FScheduledOp(item.At, item, 2, DataPos), FScheduledOp(Args.base, item));
					}
					break;
				}

				case 2:
					// This has been moved to a task. It should have been intercepted in IssueOp.
					check(false);
					break;

				default:
					check(false);
				}
			}

            break;
        }

        case EOpType::IM_INTERPOLATE:
        {
			OP::ImageInterpolateArgs args = Program.GetOpArgs<OP::ImageInterpolateArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                       FScheduledOp( args.factor, item) );
                break;

            case 1:
            {
           		MUTABLE_CPUPROFILER_SCOPE(IM_INTERPOLATE_1)
            	
                // Targets must be consecutive
                int32 count = 0;
                for ( int32 i=0
                    ; i<MUTABLE_OP_MAX_INTERPOLATE_COUNT && args.targets[i]
                    ; ++i )
                {
                    count++;
                }

                float factor = LoadScalar( FCacheAddress(args.factor,item) );

                float delta = 1.0f/(count-1);
                int32 min = (int32)floorf( factor/delta );
                int32 max = (int32)ceilf( factor/delta );

                float bifactor = factor/delta - min;

                FScheduledOpData data;
                data.Interpolate.Bifactor = bifactor;
				data.Interpolate.Min = FMath::Clamp(min, 0, count - 1);
				data.Interpolate.Max = FMath::Clamp(max, 0, count - 1);
				uint32 dataPos = uint32(HeapData.Add(data));

                if ( bifactor < UE_SMALL_NUMBER )
                {
                    AddOp( FScheduledOp( item.At, item, 2, dataPos),
                            FScheduledOp( args.targets[min], item) );
                }
                else if ( bifactor > 1.0f-UE_SMALL_NUMBER )
                {
                    AddOp( FScheduledOp( item.At, item, 2, dataPos),
                            FScheduledOp( args.targets[max], item) );
                }
                else
                {
                    AddOp( FScheduledOp( item.At, item, 2, dataPos),
                            FScheduledOp( args.targets[min], item),
                            FScheduledOp( args.targets[max], item) );
                }
                break;
            }

            case 2:
            {
           		MUTABLE_CPUPROFILER_SCOPE(IM_INTERPOLATE_2)
            		
                // Targets must be consecutive
                int32 count = 0;
                for ( int32 i=0
                    ; i<MUTABLE_OP_MAX_INTERPOLATE_COUNT && args.targets[i]
                    ; ++i )
                {
                    count++;
                }

                // Factor from 0 to 1 between the two targets
                const FScheduledOpData& Data = HeapData[item.CustomState];
                float Bifactor = Data.Interpolate.Bifactor;
                int32 Min = Data.Interpolate.Min;
                int32 Max = Data.Interpolate.Max;

                if (Bifactor < UE_SMALL_NUMBER)
                {
                    TSharedPtr<const FImage> Source = LoadImage(FCacheAddress(args.targets[Min], item));
					StoreImage(item, Source);
				}
                else if (Bifactor > 1.0f - UE_SMALL_NUMBER)
                {
                    TSharedPtr<const FImage> Source = LoadImage(FCacheAddress(args.targets[Max], item));
					StoreImage(item, Source);
				}
                else
                {
					TSharedPtr<const FImage> pMin = LoadImage(FCacheAddress(args.targets[Min], item));
                    TSharedPtr<const FImage> pMax = LoadImage(FCacheAddress(args.targets[Max], item));

                    if (pMin && pMax)
                    {						
						TSharedPtr<FImage> pNew = CloneOrTakeOver(pMin);

						// Be defensive: ensure image sizes match.
						if (pNew->GetSize() != pMax->GetSize())
						{
							MUTABLE_CPUPROFILER_SCOPE(ImageResize_ForInterpolate);
							TSharedPtr<FImage> Resized = CreateImage(pNew->GetSizeX(), pNew->GetSizeY(), pMax->GetLODCount(), pMax->GetFormat(), EInitializationType::NotInitialized);
							ImOp.ImageResizeLinear(Resized.Get(), 0, pMax.Get());
							Release(pMax);
							pMax = Resized;
						}

						// Be defensive: ensure format matches.
						if (pNew->GetFormat() != pMax->GetFormat())
						{
							MUTABLE_CPUPROFILER_SCOPE(Format_ForInterpolate);

							TSharedPtr<FImage> Formatted = CreateImage(pMax->GetSizeX(), pMax->GetSizeY(), pMax->GetLODCount(), pNew->GetFormat(), EInitializationType::NotInitialized);
							
							bool bSuccess = false;
							ImOp.ImagePixelFormat(bSuccess, Settings.ImageCompressionQuality, Formatted.Get(), pMax.Get());
							check(bSuccess);
							
							Release(pMax);
							pMax = Formatted;
						}

						int32 LevelCount = FMath::Max(pNew->GetLODCount(), pMax->GetLODCount());

						if (pNew->GetLODCount() != LevelCount)
						{
							MUTABLE_CPUPROFILER_SCOPE(Mipmap_ForInterpolate);
						
							int32 StartLevel = pNew->GetLODCount() - 1;
							// pNew is local owned, no need to CloneOrTakeOver.
							pNew->DataStorage.SetNumLODs(LevelCount);

							FMipmapGenerationSettings MipSettings{};
							ImOp.ImageMipmap(Settings.ImageCompressionQuality, pNew.Get(), pNew.Get(), StartLevel, LevelCount, MipSettings);

						}

						if (pMax->GetLODCount() != LevelCount)
						{
							MUTABLE_CPUPROFILER_SCOPE(Mipmap_ForInterpolate);

							int32 StartLevel = pMax->GetLODCount() - 1;

							TSharedPtr<FImage> MaxFix = CloneOrTakeOver(pMax);
							MaxFix->DataStorage.SetNumLODs(LevelCount);
							
							FMipmapGenerationSettings MipSettings{};
							ImOp.ImageMipmap(Settings.ImageCompressionQuality, MaxFix.Get(), MaxFix.Get(), StartLevel, LevelCount, MipSettings);

							pMax = MaxFix;
						}

                        ImageInterpolate(pNew.Get(), pMax.Get(), Bifactor);

						Release(pMax);
						StoreImage(item, pNew);
					}
                    else if (pMin)
                    {
						StoreImage(item, pMin);
					}
                    else if (pMax)
                    {
						StoreImage(item, pMax);
					}
				}

                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_SATURATE:
        {
			OP::ImageSaturateArgs args = Program.GetOpArgs<OP::ImageSaturateArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp( args.base, item ),
                        FScheduledOp::FromOpAndOptions( args.factor, item, 0 ));
                break;

            case 1:
            {
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_LUMINANCE:
        {
			OP::ImageLuminanceArgs args = Program.GetOpArgs<OP::ImageLuminanceArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp( args.base, item ) );
                break;

            case 1:
            {
           		MUTABLE_CPUPROFILER_SCOPE(IM_LUMINANCE_1)
            		
                TSharedPtr<const FImage> Base = LoadImage( FCacheAddress(args.base,item) );

				TSharedPtr<FImage> Result = CreateImage(Base->GetSizeX(), Base->GetSizeY(), Base->GetLODCount(), EImageFormat::L_UByte, EInitializationType::NotInitialized);
                ImageLuminance( Result.Get(),Base.Get() );

				Release(Base);
				StoreImage( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_SWIZZLE:
        {
			OP::ImageSwizzleArgs args = Program.GetOpArgs<OP::ImageSwizzleArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp( args.sources[0], item ),
                        FScheduledOp( args.sources[1], item ),
                        FScheduledOp( args.sources[2], item ),
                        FScheduledOp( args.sources[3], item ) );
                break;

            case 1:
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
				break;

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_COLOURMAP:
        {
			OP::ImageColourMapArgs args = Program.GetOpArgs<OP::ImageColourMapArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.base, item ),
                           FScheduledOp( args.mask, item ),
                           FScheduledOp( args.map, item ) );
                break;

            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(IM_COLOURMAP_1)
            		
                TSharedPtr<const FImage> Source = LoadImage( FCacheAddress(args.base,item) );
                TSharedPtr<const FImage> Mask = LoadImage( FCacheAddress(args.mask,item) );
                TSharedPtr<const FImage> Map = LoadImage( FCacheAddress(args.map,item) );

				bool bOnlyOneMip = (Mask->GetLODCount() < Source->GetLODCount());

				// Be defensive: ensure image sizes match.
				if (Mask->GetSize() != Source->GetSize())
				{
					MUTABLE_CPUPROFILER_SCOPE(ImageResize_ForColourmap);
					TSharedPtr<FImage> Resized = CreateImage(Source->GetSizeX(), Source->GetSizeY(), 1, Mask->GetFormat(), EInitializationType::NotInitialized);
					ImOp.ImageResizeLinear(Resized.Get(), 0, Mask.Get());
					Release(Mask);
					Mask = Resized;
				}

				TSharedPtr<FImage> Result = CreateImage(Source->GetSizeX(), Source->GetSizeY(), Source->GetLODCount(), Source->GetFormat(), EInitializationType::NotInitialized);
				ImageColourMap( Result.Get(), Source.Get(), Mask.Get(), Map.Get(), bOnlyOneMip);

				if (bOnlyOneMip)
				{
					MUTABLE_CPUPROFILER_SCOPE(ImageColourMap_MipFix);
					FMipmapGenerationSettings DummyMipSettings{};
					ImageMipmapInPlace(Settings.ImageCompressionQuality, Result.Get(), DummyMipSettings);
				}

				Release(Source);
				Release(Mask);
				Release(Map);
				StoreImage( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_GRADIENT:
        {
			OP::ImageGradientArgs args = Program.GetOpArgs<OP::ImageGradientArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp::FromOpAndOptions( args.colour0, item, 0 ),
                        FScheduledOp::FromOpAndOptions( args.colour1, item, 0 ) );
                break;

            case 1:
            {
				MUTABLE_CPUPROFILER_SCOPE(IM_GRADIENT_1)
            		
				FVector4f colour0 = LoadColor(FScheduledOp::FromOpAndOptions(args.colour0, item, 0));
				FVector4f colour1 = LoadColor(FScheduledOp::FromOpAndOptions(args.colour1, item, 0));

				TSharedPtr<FImage> Result = CreateImage(args.size[0], args.size[1], 1, EImageFormat::RGB_UByte, EInitializationType::NotInitialized);
                ImageGradient( Result.Get(), colour0, colour1 );

				StoreImage( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_BINARISE:
        {
			OP::ImageBinariseArgs args = Program.GetOpArgs<OP::ImageBinariseArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp( args.base, item ),
                        FScheduledOp::FromOpAndOptions( args.threshold, item, 0 ) );
                break;

            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(IM_BINARISE_1)
            		
                TSharedPtr<const FImage> pA = LoadImage( FCacheAddress(args.base,item) );

                float c = LoadScalar(FScheduledOp::FromOpAndOptions(args.threshold, item, 0));

                TSharedPtr<FImage> Result = CreateImage(pA->GetSizeX(), pA->GetSizeY(), pA->GetLODCount(), EImageFormat::L_UByte, EInitializationType::NotInitialized);
				ImageBinarise( Result.Get(), pA.Get(), c );

				Release(pA);
				StoreImage( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

		case EOpType::IM_INVERT:
		{
			OP::ImageInvertArgs args = Program.GetOpArgs<OP::ImageInvertArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
				AddOp(FScheduledOp(item.At, item, 1), FScheduledOp(args.base, item));
				break;

			case 1:
			{
				// This has been moved to a task. It should have been intercepted in IssueOp.
				check(false);
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::IM_PLAINCOLOUR:
        {
			OP::ImagePlainColourArgs args = Program.GetOpArgs<OP::ImagePlainColourArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
				AddOp( FScheduledOp( item.At, item, 1), FScheduledOp::FromOpAndOptions( args.colour, item, 0 ) );
                break;

            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(IM_PLAINCOLOUR_1)
            		
				FVector4f c = LoadColor(FScheduledOp::FromOpAndOptions(args.colour, item, 0));

				uint16 SizeX = args.size[0];
				uint16 SizeY = args.size[1];
				int32 LODs = args.LODs;
				
				// This means all the mip chain
				if (LODs == 0)
				{
					LODs = FMath::CeilLogTwo(FMath::Max(SizeX,SizeY));
				}

				for (int32 l=0; l<item.ExecutionOptions; ++l)
				{
					SizeX = FMath::Max(uint16(1), FMath::DivideAndRoundUp(SizeX, uint16(2)));
					SizeY = FMath::Max(uint16(1), FMath::DivideAndRoundUp(SizeY, uint16(2)));
					--LODs;
				}

                TSharedPtr<FImage> pA = CreateImage( SizeX, SizeY, FMath::Max(LODs,1), EImageFormat(args.format), EInitializationType::NotInitialized );

				ImOp.FillColor(pA.Get(), c);

				StoreImage( item, pA );
                break;
            }

            default:
                check(false);
            }

            break;
        }

		case EOpType::IM_REFERENCE:
		{
			OP::ResourceReferenceArgs Args = Program.GetOpArgs<OP::ResourceReferenceArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
			{
				TSharedPtr<FImage> Result;
				if (Args.ForceLoad)
				{
					// This should never be reached because it should have been caught as a Task in IssueOp
					check(false);
				}
				else
				{
					Result = FImage::CreateAsReference(Args.ID, Args.ImageDesc, false);
				}
				StoreImage(item, Result);
				break;
			}

			default:
				check(false);
			}

			break;
		}

        case EOpType::IM_CROP:
        {
			OP::ImageCropArgs args = Program.GetOpArgs<OP::ImageCropArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.source, item ) );
                break;

            case 1:
            {
            	MUTABLE_CPUPROFILER_SCOPE(IM_CROP_1)
            		
                TSharedPtr<const FImage> pA = LoadImage( FCacheAddress(args.source,item) );

                box< UE::Math::TIntVector2<int32> > rect;
                rect.min[0] = args.minX;
                rect.min[1] = args.minY;
                rect.size[0] = args.sizeX;
                rect.size[1] = args.sizeY;

				// Apply ther mipmap reduction to the crop rectangle.
				int32 MipsToSkip = item.ExecutionOptions;
				while ( MipsToSkip>0 && rect.size[0]>0 && rect.size[1]>0 )
				{
					rect.min[0] /= 2;
					rect.min[1] /= 2;
					rect.size[0] /= 2;
					rect.size[1] /= 2;
					MipsToSkip--;
				}

				TSharedPtr<FImage> Result;
				if (!rect.IsEmpty())
				{
					Result = CreateImage( rect.size[0], rect.size[1], 1, pA->GetFormat(), EInitializationType::NotInitialized);
					ImOp.ImageCrop(Result, Settings.ImageCompressionQuality, pA.Get(), rect);
				}

				Release(pA);
				StoreImage( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_PATCH:
        {
			// TODO: This is optimized for memory-usage but base and patch could be requested at the same time
			OP::ImagePatchArgs args = Program.GetOpArgs<OP::ImagePatchArgs>(item.At);
            switch (item.Stage)
            {
			case 0:
				AddOp(FScheduledOp(item.At, item, 1), FScheduledOp(args.base, item));
				break;

			case 1:
				AddOp(FScheduledOp(item.At, item, 2), FScheduledOp(args.patch, item));
				break;

			case 2:
            {
                MUTABLE_CPUPROFILER_SCOPE(IM_PATCH_1)

                TSharedPtr<const FImage> pA = LoadImage( FCacheAddress(args.base,item) );
                TSharedPtr<const FImage> pB = LoadImage( FCacheAddress(args.patch,item) );

				// Failsafe
				if (!pA || !pB)
				{
					Release(pB);
					StoreImage(item, pA);
					break;
				}

				// Apply the mipmap reduction to the crop rectangle.
				int32 MipsToSkip = item.ExecutionOptions;
				box<FIntVector2> rect;
				rect.min[0] = args.minX / (1 << MipsToSkip);
				rect.min[1] = args.minY / (1 << MipsToSkip);
				rect.size[0] = pB->GetSizeX();
				rect.size[1] = pB->GetSizeY();

                TSharedPtr<FImage> Result = CloneOrTakeOver(pA);

				bool bApplyPatch = !rect.IsEmpty();
				if (bApplyPatch)
				{
					// Change the block image format if it doesn't match the composed image
					// This is usually enforced at object compilation time.
					if (Result->GetFormat() != pB->GetFormat())
					{
						MUTABLE_CPUPROFILER_SCOPE(ImagPatchReformat);

						EImageFormat format = GetMostGenericFormat(Result->GetFormat(), pB->GetFormat());

						const FImageFormatData& finfo = GetImageFormatData(format);
						if (finfo.PixelsPerBlockX == 0)
						{
							format = GetUncompressedFormat(format);
						}

						if (Result->GetFormat() != format)
						{
							TSharedPtr<FImage> Formatted = CreateImage(Result->GetSizeX(), Result->GetSizeY(), Result->GetLODCount(), format, EInitializationType::NotInitialized);
							bool bSuccess = false;
							ImOp.ImagePixelFormat(bSuccess, Settings.ImageCompressionQuality, Formatted.Get(), Result.Get());
							check(bSuccess);
							Release(Result);
							Result = Formatted;
						}
						if (pB->GetFormat() != format)
						{
							TSharedPtr<FImage> Formatted = CreateImage(pB->GetSizeX(), pB->GetSizeY(), pB->GetLODCount(), format, EInitializationType::NotInitialized);
							bool bSuccess = false;
							ImOp.ImagePixelFormat(bSuccess, Settings.ImageCompressionQuality, Formatted.Get(), pB.Get());
							check(bSuccess);
							Release(pB);
							pB = Formatted;
						}
					}

					// Don't patch if below the image compression block size.
					const FImageFormatData& finfo = GetImageFormatData(Result->GetFormat());
					bApplyPatch =
						(rect.min[0] % finfo.PixelsPerBlockX == 0) &&
						(rect.min[1] % finfo.PixelsPerBlockY == 0) &&
						(rect.size[0] % finfo.PixelsPerBlockX == 0) &&
						(rect.size[1] % finfo.PixelsPerBlockY == 0) &&
						(rect.min[0] + rect.size[0]) <= Result->GetSizeX() &&
						(rect.min[1] + rect.size[1]) <= Result->GetSizeY()
						;
				}

				if (bApplyPatch)
				{
					ImOp.ImageCompose(Result.Get(), pB.Get(), rect);
					Result->Flags = 0;
				}
				else
				{
					// This happens very often when skipping mips, and floods the log.
					//UE_LOG( LogMutableCore, Verbose, TEXT("Skipped patch operation for image not fitting the block compression size. Small image? Patch rect is (%d, %d), (%d, %d), base is (%d, %d)"),
					//	rect.min[0], rect.min[1], rect.size[0], rect.size[1], Result->GetSizeX(), Result->GetSizeY());
				}

				Release(pB);
				StoreImage( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_RASTERMESH:
        {
			OP::ImageRasterMeshArgs args = Program.GetOpArgs<OP::ImageRasterMeshArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
				if (args.image)
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp::FromOpAndOptions(args.mesh, item, 0),
						FScheduledOp::FromOpAndOptions(args.projector, item, 0));
				}
				else
				{
					AddOp(FScheduledOp(item.At, item, 1),
						FScheduledOp::FromOpAndOptions(args.mesh, item, 0));
				}
                break;

			case 1:
			{
				MUTABLE_CPUPROFILER_SCOPE(IM_RASTERMESH_1)

				TSharedPtr<const FMesh> Mesh = LoadMesh(FScheduledOp::FromOpAndOptions(args.mesh, item, 0));

				// If no image, we are generating a flat mesh UV raster. This is the final stage in this case.
				if (!args.image)
				{
					uint16 SizeX = args.sizeX;
					uint16 SizeY = args.sizeY;
					UE::Math::TIntVector2<uint16> CropMin(args.CropMinX, args.CropMinY);
					UE::Math::TIntVector2<uint16> UncroppedSize(args.UncroppedSizeX, args.UncroppedSizeY);

					// Drop mips while possible
					int32 MipsToDrop = item.ExecutionOptions;
					bool bUseCrop = UncroppedSize[0] > 0;
					while (MipsToDrop && !(SizeX % 2) && !(SizeY % 2))
					{
						SizeX = FMath::Max(uint16(1), FMath::DivideAndRoundUp(SizeX, uint16(2)));
						SizeY = FMath::Max(uint16(1), FMath::DivideAndRoundUp(SizeY, uint16(2)));
						if (bUseCrop)
						{
							CropMin[0] = FMath::DivideAndRoundUp(CropMin[0], uint16(2));
							CropMin[1] = FMath::DivideAndRoundUp(CropMin[1], uint16(2));
							UncroppedSize[0] = FMath::Max(uint16(1), FMath::DivideAndRoundUp(UncroppedSize[0], uint16(2)));
							UncroppedSize[1] = FMath::Max(uint16(1), FMath::DivideAndRoundUp(UncroppedSize[1], uint16(2)));
						}
						--MipsToDrop;
					}

                    // Flat mesh UV raster
					TSharedPtr<FImage> ResultImage = CreateImage(SizeX, SizeY, 1, EImageFormat::L_UByte, EInitializationType::Black);
					if (Mesh)
					{
						ImageRasterMesh(Mesh.Get(), ResultImage.Get(), args.LayoutIndex, args.BlockId, CropMin, UncroppedSize);
						Release(Mesh);
					}

					// Stop execution.
					StoreImage(item, ResultImage);
					break;
				}

				const int32 MipsToSkip = item.ExecutionOptions;
				int32 ProjectionMip = MipsToSkip;

				FScheduledOpData Data;
				Data.RasterMesh.Mip = ProjectionMip;
				Data.RasterMesh.MipValue = static_cast<float>(ProjectionMip);
				FProjector Projector = LoadProjector(FScheduledOp::FromOpAndOptions(args.projector, item, 0));

				EMinFilterMethod MinFilterMethod = Invoke([&]() -> EMinFilterMethod
				{
					if (ForcedProjectionMode == 0)
					{
						return EMinFilterMethod::None;
					}
					else if (ForcedProjectionMode == 1)
					{
						return EMinFilterMethod::TotalAreaHeuristic;
					}
						
					return static_cast<EMinFilterMethod>(args.MinFilterMethod);
				});

				if (MinFilterMethod == EMinFilterMethod::TotalAreaHeuristic)
				{
					FVector2f TargetImageSizeF = FVector2f(
						FMath::Max(args.sizeX >> MipsToSkip, 1),
						FMath::Max(args.sizeY >> MipsToSkip, 1));
					FVector2f SourceImageSizeF = FVector2f(args.SourceSizeX, args.SourceSizeY);
						
					if (Mesh)
					{ 
						const float ComputedMip = ComputeProjectedFootprintBestMip(Mesh.Get(), Projector, TargetImageSizeF, SourceImageSizeF);

						Data.RasterMesh.MipValue = FMath::Max(0.0f, ComputedMip + GlobalProjectionLodBias);
						Data.RasterMesh.Mip = static_cast<uint8>(FMath::FloorToInt32(Data.RasterMesh.MipValue));
					}
				}
		
				const int32 DataHeapAddress = HeapData.Add(Data);

				// Mesh is need again in the next stage, store it in the heap.
				HeapData[DataHeapAddress].Resource = Mesh;

				AddOp(FScheduledOp(item.At, item, 2, DataHeapAddress),
					FScheduledOp::FromOpAndOptions(args.projector, item, 0),
					FScheduledOp::FromOpAndOptions(args.image, item, Data.RasterMesh.Mip),
					FScheduledOp(args.mask, item),
					FScheduledOp::FromOpAndOptions(args.angleFadeProperties, item, 0));

				break;
			}

            case 2:
            {
				MUTABLE_CPUPROFILER_SCOPE(IM_RASTERMESH_2)

				if (!args.image)
				{
					// This case is treated at the previous stage.
					check(false);
					StoreImage(item, nullptr);
					break;
				}

				FScheduledOpData& Data = HeapData[item.CustomState];

				// Unsafe downcast, should be fine as it is known to be a Mesh.
				TSharedPtr<const FMesh> Mesh = StaticCastSharedPtr<FMesh>(ConstCastSharedPtr<FResource>(Data.Resource));
				Data.Resource = nullptr;

				if (!Mesh)
				{
					check(false);
					StoreImage(item, nullptr);
					break;
				}

				uint16 SizeX = args.sizeX;
				uint16 SizeY = args.sizeY;
				UE::Math::TIntVector2<uint16> CropMin(args.CropMinX, args.CropMinY);
				UE::Math::TIntVector2<uint16> UncroppedSize(args.UncroppedSizeX, args.UncroppedSizeY);

				// Drop mips while possible
				int32 MipsToDrop = item.ExecutionOptions;
				bool bUseCrop = UncroppedSize[0] > 0;
				while (MipsToDrop && !(SizeX % 2) && !(SizeY % 2))
				{
					SizeX = FMath::Max(uint16(1),FMath::DivideAndRoundUp(SizeX, uint16(2)));
					SizeY = FMath::Max(uint16(1),FMath::DivideAndRoundUp(SizeY, uint16(2)));
					if (bUseCrop)
					{
						CropMin[0] = FMath::DivideAndRoundUp(CropMin[0], uint16(2));
						CropMin[1] = FMath::DivideAndRoundUp(CropMin[1], uint16(2));
						UncroppedSize[0] = FMath::Max(uint16(1), FMath::DivideAndRoundUp(UncroppedSize[0], uint16(2)));
						UncroppedSize[1] = FMath::Max(uint16(1), FMath::DivideAndRoundUp(UncroppedSize[1], uint16(2)));
					}
					--MipsToDrop;
				}

				// Raster with projection
				TSharedPtr<const FImage> Source = LoadImage(FCacheAddress(args.image, item.ExecutionIndex, Data.RasterMesh.Mip));

				TSharedPtr<const FImage> Mask = nullptr;
				if (args.mask)
				{
					Mask = LoadImage(FCacheAddress(args.mask, item));

					// TODO: This shouldn't happen, but be defensive.
					FImageSize ResultSize(SizeX, SizeY);
					if (Mask && Mask->GetSize()!= ResultSize)
					{
						MUTABLE_CPUPROFILER_SCOPE(ImageResize_MaskFixForProjection);

						TSharedPtr<FImage> Resized = CreateImage(SizeX, SizeY, Mask->GetLODCount(), Mask->GetFormat(), EInitializationType::NotInitialized);
						ImOp.ImageResizeLinear(Resized.Get(), 0, Mask.Get());
						Release(Mask);
						Mask = Resized;
					}
				}

				float fadeStart = 180.0f;
				float fadeEnd = 180.0f;
				if ( args.angleFadeProperties )
				{
					FVector4f fadeProperties = LoadColor(FScheduledOp::FromOpAndOptions(args.angleFadeProperties, item, 0));
					fadeStart = fadeProperties[0];
					fadeEnd = fadeProperties[1];
				}
				const float FadeStartRad = FMath::DegreesToRadians(fadeStart);
				const float FadeEndRad = FMath::DegreesToRadians(fadeEnd);

				EImageFormat Format = Source ? GetUncompressedFormat(Source->GetFormat()) : EImageFormat::L_UByte;

				if (Source && Source->GetFormat()!=Format)
				{
					MUTABLE_CPUPROFILER_SCOPE(RunCode_RasterMesh_ReformatSource);
					TSharedPtr<FImage> Formatted = CreateImage(Source->GetSizeX(), Source->GetSizeY(), Source->GetLODCount(), Format, EInitializationType::NotInitialized);
					bool bSuccess = false;
					ImOp.ImagePixelFormat(bSuccess, Settings.ImageCompressionQuality, Formatted.Get(), Source.Get());
					check(bSuccess); 
					Release(Source);
					Source = Formatted;
				}
			
				EMinFilterMethod MinFilterMethod = Invoke([&]() -> EMinFilterMethod
				{
					if (ForcedProjectionMode == 0)
					{
						return EMinFilterMethod::None;
					}
					else if (ForcedProjectionMode == 1)
					{
						return EMinFilterMethod::TotalAreaHeuristic;
					}
						
					return static_cast<EMinFilterMethod>(args.MinFilterMethod);
				});

				if (MinFilterMethod == EMinFilterMethod::TotalAreaHeuristic)
				{
					const uint16 Mip = Data.RasterMesh.Mip;
					const FImageSize ExpectedSourceSize = FImageSize(
							FMath::Max<uint16>(args.SourceSizeX >> Mip, 1), 
							FMath::Max<uint16>(args.SourceSizeY >> Mip, 1));

					if (Source->GetSize() != ExpectedSourceSize)
					{
						MUTABLE_CPUPROFILER_SCOPE(RunCode_ImageRasterMesh_SizeFixup);	
						
						TSharedPtr<FImage> Resized = CreateImage(ExpectedSourceSize.X, ExpectedSourceSize.Y, 1, Format, EInitializationType::NotInitialized);
						ImOp.ImageResizeLinear(Resized.Get(), Settings.ImageCompressionQuality, Source.Get());
						
						Release(Source);
						Source = Resized;	
					}
				}

				// Allocate memory for the temporary buffers
				FScratchImageProject Scratch;
				Scratch.Vertices.SetNum(Mesh->GetVertexCount());
				Scratch.CulledVertex.SetNum(Mesh->GetVertexCount());

				ESamplingMethod SamplingMethod = Invoke([&]() -> ESamplingMethod
				{
					if (ForcedProjectionMode == 0)
					{
						return ESamplingMethod::Point;
					}
					else if (ForcedProjectionMode == 1)
					{
						return ESamplingMethod::BiLinear;
					}
					
					return static_cast<ESamplingMethod>(args.SamplingMethod);
				});

				if (SamplingMethod == ESamplingMethod::BiLinear)
				{
					if (Source->GetLODCount() < 2 && Source->GetSizeX() > 1 && Source->GetSizeY() > 1)
					{
						MUTABLE_CPUPROFILER_SCOPE(RunCode_RasterMesh_BilinearMipGen);

						TSharedPtr<FImage> OwnedSource = CloneOrTakeOver(Source);

						OwnedSource->DataStorage.SetNumLODs(2);
						ImageMipmapInPlace(0, OwnedSource.Get(), FMipmapGenerationSettings{});

						Source = OwnedSource;
					}
				}

				// Allocate new image after bilinear mip generation to reduce operation memory peak.
				TSharedPtr<FImage> New = CreateImage(SizeX, SizeY, 1, Format, EInitializationType::Black);

				if (args.projector && Source && Source->GetSizeX() > 0 && Source->GetSizeY() > 0)
				{
					FProjector Projector = LoadProjector(FScheduledOp::FromOpAndOptions(args.projector, item, 0));

					switch (Projector.type)
					{
					case EProjectorType::Planar:
						ImageRasterProjectedPlanar(Mesh.Get(), New.Get(),
							Source.Get(), Mask.Get(),
							args.bIsRGBFadingEnabled, args.bIsAlphaFadingEnabled,
							SamplingMethod,
							FadeStartRad, FadeEndRad, FMath::Frac(Data.RasterMesh.MipValue),
							args.LayoutIndex, args.BlockId,
							CropMin, UncroppedSize,
							&Scratch, bUseProjectionVectorImpl);
						break;

					case EProjectorType::Wrapping:
						ImageRasterProjectedWrapping(Mesh.Get(), New.Get(),
							Source.Get(), Mask.Get(),
							args.bIsRGBFadingEnabled, args.bIsAlphaFadingEnabled,
							SamplingMethod,
							FadeStartRad, FadeEndRad, FMath::Frac(Data.RasterMesh.MipValue),
							args.LayoutIndex, args.BlockId,
							CropMin, UncroppedSize,
							&Scratch, bUseProjectionVectorImpl);
						break;

					case EProjectorType::Cylindrical:
						ImageRasterProjectedCylindrical(Mesh.Get(), New.Get(),
							Source.Get(), Mask.Get(),
							args.bIsRGBFadingEnabled, args.bIsAlphaFadingEnabled,
							SamplingMethod,
							FadeStartRad, FadeEndRad, FMath::Frac(Data.RasterMesh.MipValue),
							args.LayoutIndex,
							Projector.projectionAngle,
							CropMin, UncroppedSize,
							&Scratch, bUseProjectionVectorImpl);
						break;

					default:
						check(false);
						break;
					}
				}

				Release(Mesh);
				Release(Source);
				Release(Mask);
				StoreImage(item, New);

                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_MAKEGROWMAP:
        {
			OP::ImageMakeGrowMapArgs args = Program.GetOpArgs<OP::ImageMakeGrowMapArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1), FScheduledOp( args.mask, item) );
                break;

            case 1:
            {
                MUTABLE_CPUPROFILER_SCOPE(IM_MAKEGROWMAP_1)

                TSharedPtr<const FImage> Mask = LoadImage( FCacheAddress(args.mask,item) );

                TSharedPtr<FImage> Result = CreateImage( Mask->GetSizeX(), Mask->GetSizeY(), Mask->GetLODCount(), EImageFormat::L_UByte, EInitializationType::NotInitialized);

                ImageMakeGrowMap(Result.Get(), Mask.Get(), args.border );
				Result->Flags |= FImage::IF_CANNOT_BE_SCALED;

				Release(Mask);
                StoreImage( item, Result);
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_DISPLACE:
        {
			OP::ImageDisplaceArgs args = Program.GetOpArgs<OP::ImageDisplaceArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp( args.source, item ),
                        FScheduledOp( args.displacementMap, item ) );
				break;

            case 1:
            {
                MUTABLE_CPUPROFILER_SCOPE(IM_DISPLACE_1)

                TSharedPtr<const FImage> Source = LoadImage( FCacheAddress(args.source,item) );
                TSharedPtr<const FImage> pMap = LoadImage( FCacheAddress(args.displacementMap,item) );

				if (!Source)
				{
					Release(pMap);
					StoreImage(item, nullptr);
					break;
				}

				// TODO: This shouldn't happen: displacement maps cannot be scaled because their information
				// is resolution sensitive (pixel offsets). If the size doesn't match, scale the source, apply 
				// displacement and then unscale it.
				FImageSize OriginalSourceScale = Source->GetSize();
				if (OriginalSourceScale[0]>0 && OriginalSourceScale[1]>0 && OriginalSourceScale != pMap->GetSize())
				{
					MUTABLE_CPUPROFILER_SCOPE(ImageResize_EmergencyHackForDisplacementStep1);

					TSharedPtr<FImage> Resized = CreateImage(pMap->GetSizeX(), pMap->GetSizeY(), Source->GetLODCount(), Source->GetFormat(), EInitializationType::NotInitialized);
					ImOp.ImageResizeLinear(Resized.Get(), 0, Source.Get());
					Release(Source);
					Source = Resized;
				}

				// This works based on the assumption that displacement maps never read from a position they actually write to.
				// Since they are used for UV border expansion, this should always be the case.
				TSharedPtr<FImage> Result = CloneOrTakeOver(Source);

				if (OriginalSourceScale[0] > 0 && OriginalSourceScale[1] > 0)
				{
					ImageDisplace(Result.Get(), Result.Get(), pMap.Get());

					if (OriginalSourceScale != Result->GetSize())
					{
						MUTABLE_CPUPROFILER_SCOPE(ImageResize_EmergencyHackForDisplacementStep2);
						TSharedPtr<FImage> Resized = CreateImage(OriginalSourceScale[0], OriginalSourceScale[1], Result->GetLODCount(), Result->GetFormat(), EInitializationType::NotInitialized);
						ImOp.ImageResizeLinear(Resized.Get(), 0, Result.Get());
						Release(Result);
						Result = Resized;
					}
				}

				Release(pMap);
                StoreImage( item, Result);
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::IM_TRANSFORM:
        {
            const OP::ImageTransformArgs Args = Program.GetOpArgs<OP::ImageTransformArgs>(item.At);

            switch (item.Stage)
            {
            case 0:
			{
				const TArray<FScheduledOp, TFixedAllocator<2>> Deps = 
				{
					FScheduledOp(Args.ScaleX, item),
					FScheduledOp(Args.ScaleY, item),
				};

                AddOp(FScheduledOp(item.At, item, 1), Deps);

				break;
			}
			case 1:
			{
            	MUTABLE_CPUPROFILER_SCOPE(IM_TRANSFORM_1)

				FVector2f Scale = FVector2f(
                        Args.ScaleX ? LoadScalar(FCacheAddress(Args.ScaleX, item)) : 1.0f,
                        Args.ScaleY ? LoadScalar(FCacheAddress(Args.ScaleY, item)) : 1.0f);
	
				using FUint16Vector2 = UE::Math::TIntVector2<uint16>;
				const FUint16Vector2 DestSizeI = Invoke([&]() 
				{
					int32 MipsToDrop = item.ExecutionOptions;
					
					FUint16Vector2 Size = FUint16Vector2(
							Args.SizeX > 0 ? Args.SizeX : Args.SourceSizeX, 
							Args.SizeY > 0 ? Args.SizeY : Args.SourceSizeY); 

					while (MipsToDrop && !(Size.X % 2) && !(Size.Y % 2))
					{
						Size.X = FMath::Max(uint16(1), FMath::DivideAndRoundUp(Size.X, uint16(2)));
						Size.Y = FMath::Max(uint16(1), FMath::DivideAndRoundUp(Size.Y, uint16(2)));
						--MipsToDrop;
					}

					return FUint16Vector2(FMath::Max(Size.X, uint16(1)), FMath::Max(Size.Y, uint16(1)));
				});

				const FVector2f DestSize   = FVector2f(DestSizeI.X, DestSizeI.Y);
				const FVector2f SourceSize = FVector2f(FMath::Max(Args.SourceSizeX, uint16(1)), FMath::Max(Args.SourceSizeY, uint16(1)));

				FVector2f AspectCorrectionScale = FVector2f(1.0f, 1.0f);
				if (Args.bKeepAspectRatio)
				{
					const float DestAspectOverSrcAspect = (DestSize.X * SourceSize.Y) / (DestSize.Y * SourceSize.X);

					AspectCorrectionScale = DestAspectOverSrcAspect > 1.0f 
										  ? FVector2f(1.0f/DestAspectOverSrcAspect, 1.0f) 
										  : FVector2f(1.0f, DestAspectOverSrcAspect); 
				}
			
				const FTransform2f Transform = FTransform2f(FVector2f(-0.5f))
					.Concatenate(FTransform2f(FScale2f(Scale)))
					.Concatenate(FTransform2f(FScale2f(AspectCorrectionScale)))
					.Concatenate(FTransform2f(FVector2f(0.5f)));

				FBox2f NormalizedCropRect(ForceInit);
				NormalizedCropRect += Transform.TransformPoint(FVector2f(0.0f, 0.0f));
				NormalizedCropRect += Transform.TransformPoint(FVector2f(1.0f, 0.0f));
				NormalizedCropRect += Transform.TransformPoint(FVector2f(0.0f, 1.0f));
				NormalizedCropRect += Transform.TransformPoint(FVector2f(1.0f, 1.0f));

				const FVector2f ScaledSourceSize = NormalizedCropRect.GetSize() * DestSize;

				const float BestMip = 
					FMath::Log2(FMath::Max(1.0f, FMath::Square(SourceSize.GetMin()))) * 0.5f - 
				    FMath::Log2(FMath::Max(1.0f, FMath::Square(ScaledSourceSize.GetMin()))) * 0.5f;

				FScheduledOpData OpHeapData;
				OpHeapData.ImageTransform.SizeX = DestSizeI.X;
				OpHeapData.ImageTransform.SizeY = DestSizeI.Y;
				FPlatformMath::StoreHalf(&OpHeapData.ImageTransform.ScaleXEncodedHalf, Scale.X);
				FPlatformMath::StoreHalf(&OpHeapData.ImageTransform.ScaleYEncodedHalf, Scale.Y);
				OpHeapData.ImageTransform.MipValue = BestMip + GlobalImageTransformLodBias;

				const int32 HeapDataAddress = HeapData.Add(OpHeapData);

				const uint8 Mip = static_cast<uint8>(FMath::Max(0, FMath::FloorToInt(OpHeapData.ImageTransform.MipValue)));
				const TArray<FScheduledOp, TFixedAllocator<4>> Deps = 
				{
					FScheduledOp::FromOpAndOptions(Args.Base, item, Mip),
					FScheduledOp(Args.OffsetX,  item),
					FScheduledOp(Args.OffsetY,  item),
					FScheduledOp(Args.Rotation, item) 
				};
				
                AddOp(FScheduledOp(item.At, item, 2, HeapDataAddress), Deps);

				break;
			}
            case 2:
            {
				MUTABLE_CPUPROFILER_SCOPE(IM_TRANSFORM_2);
			
				const FScheduledOpData OpHeapData = HeapData[item.CustomState];

				const uint8 Mip = static_cast<uint8>(FMath::Max(0, FMath::FloorToInt(OpHeapData.ImageTransform.MipValue)));
				TSharedPtr<const FImage> Source = LoadImage(FCacheAddress(Args.Base, item.ExecutionIndex, Mip));

				const FVector2f Offset = FVector2f(
                        Args.OffsetX ? LoadScalar(FCacheAddress(Args.OffsetX, item)) : 0.0f,
                        Args.OffsetY ? LoadScalar(FCacheAddress(Args.OffsetY, item)) : 0.0f);

                FVector2f Scale = FVector2f(
						FPlatformMath::LoadHalf(&OpHeapData.ImageTransform.ScaleXEncodedHalf),
						FPlatformMath::LoadHalf(&OpHeapData.ImageTransform.ScaleYEncodedHalf));

				FVector2f AspectCorrectionScale = FVector2f(1.0f, 1.0f);
				if (Args.bKeepAspectRatio)
				{
					const FVector2f DestSize   = FVector2f(OpHeapData.ImageTransform.SizeX, OpHeapData.ImageTransform.SizeY);
					const FVector2f SourceSize = FVector2f(FMath::Max(Args.SourceSizeX, uint16(1)), FMath::Max(Args.SourceSizeY, uint16(1)));
					
					const float DestAspectOverSrcAspect = (DestSize.X * SourceSize.Y) / (DestSize.Y * SourceSize.X);
					
					AspectCorrectionScale = DestAspectOverSrcAspect > 1.0f 
										  ? FVector2f(1.0f/DestAspectOverSrcAspect, 1.0f) 
										  : FVector2f(1.0f, DestAspectOverSrcAspect); 
				}

				// Map Range [0..1] to a full rotation
                const float RotationRad = LoadScalar(FCacheAddress(Args.Rotation, item)) * UE_TWO_PI;
	
				EImageFormat SourceFormat = Source->GetFormat();
				EImageFormat Format = GetUncompressedFormat(SourceFormat);

				if (Format != SourceFormat)
				{
					MUTABLE_CPUPROFILER_SCOPE(RunCode_ImageTransform_FormatFixup);	
					TSharedPtr<FImage> Formatted = CreateImage(Source->GetSizeX(), Source->GetSizeY(), Source->GetLODCount(), Format, EInitializationType::NotInitialized);
					bool bSuccess = false;
					ImOp.ImagePixelFormat(bSuccess, Settings.ImageCompressionQuality, Formatted.Get(), Source.Get());
					check(bSuccess); 

					Release(Source);
					Source = Formatted;
				}

				const FImageSize ExpectedSourceSize = FImageSize(
						FMath::Max<uint16>(Args.SourceSizeX >> (uint16)Mip, 1), 
						FMath::Max<uint16>(Args.SourceSizeY >> (uint16)Mip, 1));
				if (Source->GetSize() != ExpectedSourceSize)
				{
					MUTABLE_CPUPROFILER_SCOPE(RunCode_ImageTransform_SizeFixup);	
					
					TSharedPtr<FImage> Resized = CreateImage(ExpectedSourceSize.X, ExpectedSourceSize.Y, 1, Format, EInitializationType::NotInitialized);
					ImOp.ImageResizeLinear(Resized.Get(), Settings.ImageCompressionQuality, Source.Get());
					
					Release(Source);
					Source = Resized;	
				}

				if (Source->GetLODCount() < 2 && Source->GetSizeX() > 1 && Source->GetSizeY() > 1)
				{
					MUTABLE_CPUPROFILER_SCOPE(RunCode_ImageTransform_BilinearMipGen);

					TSharedPtr<FImage> OwnedSource = CloneOrTakeOver(Source);
					OwnedSource->DataStorage.SetNumLODs(2);

					ImageMipmapInPlace(0, OwnedSource.Get(), FMipmapGenerationSettings{});

					Source = OwnedSource;
				}

				Scale.X = FMath::IsNearlyZero(Scale.X, UE_KINDA_SMALL_NUMBER) ? UE_KINDA_SMALL_NUMBER : Scale.X;
				Scale.Y = FMath::IsNearlyZero(Scale.Y, UE_KINDA_SMALL_NUMBER) ? UE_KINDA_SMALL_NUMBER : Scale.Y;

				AspectCorrectionScale.X = FMath::IsNearlyZero(AspectCorrectionScale.X, UE_KINDA_SMALL_NUMBER) 
									    ? UE_KINDA_SMALL_NUMBER 
										: AspectCorrectionScale.X;

				AspectCorrectionScale.Y = FMath::IsNearlyZero(AspectCorrectionScale.Y, UE_KINDA_SMALL_NUMBER) 
										? UE_KINDA_SMALL_NUMBER 
										: AspectCorrectionScale.Y;

				const FTransform2f Transform = FTransform2f(FVector2f(-0.5f))
						.Concatenate(FTransform2f(FScale2f(Scale)))
						.Concatenate(FTransform2f(FQuat2f(RotationRad)))
						.Concatenate(FTransform2f(FScale2f(AspectCorrectionScale)))
						.Concatenate(FTransform2f(Offset + FVector2f(0.5f)));

				const EAddressMode AddressMode = static_cast<EAddressMode>(Args.AddressMode);

				const EInitializationType InitType = AddressMode == EAddressMode::ClampToBlack 
											       ? EInitializationType::Black
											       : EInitializationType::NotInitialized;

				TSharedPtr<FImage> Result = CreateImage(
						OpHeapData.ImageTransform.SizeX, OpHeapData.ImageTransform.SizeY, 1, Format, InitType);

				const float MipFactor = FMath::Frac(FMath::Max(0.0f, OpHeapData.ImageTransform.MipValue));
				ImageTransform(Result.Get(), Source.Get(), Transform, MipFactor, AddressMode, bUseImageTransformVectorImpl);

				Release(Source);
				StoreImage(item, Result);

                break;
            }

            default:
                check(false);
            }

			break;
		}

        default:
            if (type!=EOpType::NONE)
            {
                // Operation not implemented
                check( false );
            }
            break;
        }
    }	
	
	//---------------------------------------------------------------------------------------------
    TSharedPtr<FRangeIndex> CodeRunner::BuildCurrentOpRangeIndex( const FScheduledOp& item, const FParameters* pParams, const FModel* pModel, int32 parameterIndex )
    {
        if (!item.ExecutionIndex)
        {
            return nullptr;
        }

        // \todo: optimise to avoid allocating the index here, we could access internal
        // data directly.
		TSharedPtr<FRangeIndex> Index = pParams->NewRangeIndex( parameterIndex );
        if (!Index)
        {
            return nullptr;
        }

		const FProgram& Program = Model->GetPrivate()->Program;
		const FParameterDesc& paramDesc = Program.Parameters[ parameterIndex ];
        for( int32 rangeIndexInParam=0;
             rangeIndexInParam<paramDesc.Ranges.Num();
             ++rangeIndexInParam )
        {
            uint32 rangeIndexInModel = paramDesc.Ranges[rangeIndexInParam];
            const ExecutionIndex& currentIndex = GetMemory().GetRangeIndex( item.ExecutionIndex );
            int32 Position = currentIndex.GetFromModelRangeIndex(rangeIndexInModel);
			Index->Values[rangeIndexInParam] = Position;
        }

        return Index;
    }


    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Bool(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
        MUTABLE_CPUPROFILER_SCOPE(RunCode_Bool);

		const FProgram& Program = Model->GetPrivate()->Program;
		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::BO_CONSTANT:
        {
			OP::BoolConstantArgs args = Program.GetOpArgs<OP::BoolConstantArgs>(item.At);
            bool result = args.value;
            StoreBool( item, result );
            break;
        }

        case EOpType::BO_PARAMETER:
        {
			OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>(item.At);
            bool result = false;
			TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex( item, pParams, pModel, args.variable );
            result = pParams->GetBoolValue( args.variable, Index.Get() );
            StoreBool( item, result );
            break;
        }

        case EOpType::BO_LESS:
        {
			OP::BoolLessArgs args = Program.GetOpArgs<OP::BoolLessArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp( args.a, item),
                        FScheduledOp( args.b, item) );
                break;

            case 1:
            {
                float a = LoadScalar( FCacheAddress(args.a,item) );
                float b = LoadScalar( FCacheAddress(args.b,item) );
                bool result = a<b;
                StoreBool( item, result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::BO_AND:
        {
			OP::BoolBinaryArgs args = Program.GetOpArgs<OP::BoolBinaryArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                {
                    // Try to avoid the op entirely if we have some children cached
                    bool skip = false;
                    if ( args.a && GetMemory().IsValid( FCacheAddress(args.a,item) ) )
                    {
                         bool a = LoadBool( FCacheAddress(args.a,item) );
                         if (!a)
                         {
                            StoreBool( item, false );
                            skip=true;
                         }
                    }

                    if ( !skip && args.b && GetMemory().IsValid( FCacheAddress(args.b,item) ) )
                    {
                         bool b = LoadBool( FCacheAddress(args.b,item) );
                         if (!b)
                         {
                            StoreBool( item, false );
                            skip=true;
                         }
                    }

                    if (!skip)
                    {
                        AddOp( FScheduledOp( item.At, item, 1),
                               FScheduledOp( args.a, item));
                    }
				break;
                }

            case 1:
            {
                bool a = args.a ? LoadBool( FCacheAddress(args.a,item) ) : true;
                if (!a)
                {
                    StoreBool( item, false );
                }
                else
                {
                    AddOp( FScheduledOp( item.At, item, 2),
                           FScheduledOp( args.b, item));
                }
                break;
            }

            case 2:
            {
                // We arrived here because a is true
                bool b = args.b ? LoadBool( FCacheAddress(args.b,item) ) : true;
                StoreBool( item, b );
                break;
            }

            default:
                check(false);
            }
            break;
        }

        case EOpType::BO_OR:
        {
			OP::BoolBinaryArgs args = Program.GetOpArgs<OP::BoolBinaryArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                {
                    // Try to avoid the op entirely if we have some children cached
                    bool skip = false;
                    if ( args.a && GetMemory().IsValid( FCacheAddress(args.a,item) ) )
                    {
                         bool a = LoadBool( FCacheAddress(args.a,item) );
                         if (a)
                         {
                            StoreBool( item, true );
                            skip=true;
                         }
                    }

                    if ( !skip && args.b && GetMemory().IsValid( FCacheAddress(args.b,item) ) )
                    {
                         bool b = LoadBool( FCacheAddress(args.b,item) );
                         if (b)
                         {
                            StoreBool( item, true );
                            skip=true;
                         }
                    }

                    if (!skip)
                    {
                        AddOp( FScheduledOp( item.At, item, 1),
                               FScheduledOp( args.a, item));
                    }
				break;
                }

            case 1:
            {
                bool a = args.a ? LoadBool( FCacheAddress(args.a,item) ) : false;
                if (a)
                {
                    StoreBool( item, true );
                }
                else
                {
                    AddOp( FScheduledOp( item.At, item, 2),
                           FScheduledOp( args.b, item));
                }
                break;
            }

            case 2:
            {
                // We arrived here because a is false
                bool b = args.b ? LoadBool( FCacheAddress(args.b,item) ) : false;
                StoreBool( item, b );
                break;
            }

            default:
                check(false);
            }
            break;
        }

        case EOpType::BO_NOT:
        {
			OP::BoolNotArgs args = Program.GetOpArgs<OP::BoolNotArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.source, item) );
                break;

            case 1:
            {
                bool result = !LoadBool( FCacheAddress(args.source,item) );
                StoreBool( item, result );
                break;
            }

            default:
                check(false);
            }
            break;
        }

        case EOpType::BO_EQUAL_INT_CONST:
        {
			OP::BoolEqualScalarConstArgs args = Program.GetOpArgs<OP::BoolEqualScalarConstArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.value, item) );
                break;

            case 1:
            {
                int32 a = LoadInt( FCacheAddress(args.value,item) );
                bool result = a == args.constant;
                StoreBool( item, result );
                break;
            }

            default:
                check(false);
            }
            break;
        }

        default:
            check( false );
            break;
        }
    }

    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Int(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
        MUTABLE_CPUPROFILER_SCOPE(RunCode_Int);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::NU_CONSTANT:
        {
			OP::IntConstantArgs args = Program.GetOpArgs<OP::IntConstantArgs>(item.At);
            int32 result = args.value;
            StoreInt( item, result );
            break;
        }

        case EOpType::NU_PARAMETER:
        {
			OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>(item.At);
			TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex( item, pParams, pModel, args.variable );
            int32 result = pParams->GetIntValue( args.variable, Index.Get());

            // Check that the value is actually valid. Otherwise set the default.
            if ( pParams->GetIntPossibleValueCount( args.variable ) )
            {
                bool valid = false;
                for ( int32 i=0;
                      (!valid) && i<pParams->GetIntPossibleValueCount( args.variable );
                      ++i )
                {
                    if ( result == pParams->GetIntPossibleValue( args.variable, i ) )
                    {
                        valid = true;
                    }
                }

                if (!valid)
                {
                    result = pParams->GetIntPossibleValue( args.variable, 0 );
                }
            }

            StoreInt( item, result );
            break;
        }

        default:
            check( false );
            break;
        }
    }

    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Scalar(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
        MUTABLE_CPUPROFILER_SCOPE(RunCode_Scalar);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::SC_CONSTANT:
        {
			OP::ScalarConstantArgs args = Program.GetOpArgs<OP::ScalarConstantArgs>(item.At);
            float result = args.value;
            StoreScalar( item, result );
            break;
        }

        case EOpType::SC_PARAMETER:
        {
			OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>(item.At);
			TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex( item, pParams, pModel, args.variable );
            float result = pParams->GetFloatValue( args.variable, Index.Get());
            StoreScalar( item, result );
            break;
        }

        case EOpType::SC_CURVE:
        {
			OP::ScalarCurveArgs args = Program.GetOpArgs<OP::ScalarCurveArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                AddOp( FScheduledOp( item.At, item, 1),
                        FScheduledOp( args.time, item) );
                break;

            case 1:
            {
                float time = LoadScalar( FCacheAddress(args.time,item) );

                const FRichCurve& Curve = Program.ConstantCurves[args.curve];
                float Result = Curve.Eval(time);

                StoreScalar( item, Result );
                break;
            }

            default:
                check(false);
            }
            break;
        }

        case EOpType::SC_MULTIPLYADD:
            // \TODO
            check( false );
            break;

        case EOpType::SC_ARITHMETIC:
        {
			OP::ArithmeticArgs args = Program.GetOpArgs<OP::ArithmeticArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.a, item),
                           FScheduledOp( args.b, item) );
                break;

            case 1:
            {
                float a = LoadScalar( FCacheAddress(args.a,item) );
                float b = LoadScalar( FCacheAddress(args.b,item) );

                float result = 1.0f;
                switch (args.operation)
                {
                case OP::ArithmeticArgs::ADD:
                    result = a + b;
                    break;

                case OP::ArithmeticArgs::MULTIPLY:
                    result = a * b;
                    break;

                case OP::ArithmeticArgs::SUBTRACT:
                    result = a - b;
                    break;

                case OP::ArithmeticArgs::DIVIDE:
                    result = a / b;
                    break;

                default:
                    checkf(false, TEXT("Arithmetic operation not implemented."));
                    break;
                }

                StoreScalar( item, result );
                break;
            }

            default:
                check(false);
            }
            break;
        }

        default:
            check( false );
            break;
        }
    }

    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_String(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
        MUTABLE_CPUPROFILER_SCOPE(RunCode_String );

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType( item.At );
        switch ( type )
        {

        case EOpType::ST_CONSTANT:
        {
			OP::ResourceConstantArgs args = Program.GetOpArgs<OP::ResourceConstantArgs>( item.At );
            check( args.value < (uint32)pModel->GetPrivate()->Program.ConstantStrings.Num() );

            const FString& result = Program.ConstantStrings[args.value];
            StoreString( item, MakeShared<String>(result) );

            break;
        }

        case EOpType::ST_PARAMETER:
        {
			OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>( item.At );
			TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex( item, pParams, pModel, args.variable );
			FString result;
			pParams->GetStringValue(args.variable, result, Index.Get());
            StoreString( item, MakeShared<String>(result) );
            break;
        }

        default:
            check( false );
            break;
        }
    }


    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Colour(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
		MUTABLE_CPUPROFILER_SCOPE(RunCode_Colour);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);

        switch ( type )
        {

        case EOpType::CO_CONSTANT:
        {
			OP::ColourConstantArgs args = Program.GetOpArgs<OP::ColourConstantArgs>(item.At);
			FVector4f result;
            result[0] = args.value[0];
            result[1] = args.value[1];
            result[2] = args.value[2];
            result[3] = args.value[3];
            StoreColor( item, result );
            break;
        }

        case EOpType::CO_PARAMETER:
        {
			OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>(item.At);
			TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex( item, pParams, pModel, args.variable );
            FVector4f V;
            pParams->GetColourValue( args.variable, V, Index.Get());
            StoreColor( item, V );
            break;
        }

        case EOpType::CO_SAMPLEIMAGE:
        {
			OP::ColourSampleImageArgs args = Program.GetOpArgs<OP::ColourSampleImageArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.x, item),
                           FScheduledOp( args.y, item),
						   // Don't skip mips for the texture to sample
                           FScheduledOp::FromOpAndOptions( args.image, item, 0) );
                break;

            case 1:
            {
                float x = args.x ? LoadScalar( FCacheAddress(args.x,item) ) : 0.5f;
                float y = args.y ? LoadScalar( FCacheAddress(args.y,item) ) : 0.5f;

                TSharedPtr<const FImage> pImage = LoadImage(FScheduledOp::FromOpAndOptions(args.image, item, 0));

				FVector4f result;
                if (pImage)
                {
                    if (args.filter)
                    {
                        // TODO
                        result = pImage->Sample(FVector2f(x, y));
                    }
                    else
                    {
                        result = pImage->Sample(FVector2f(x, y));
                    }
                }
                else
                {
                    result = FVector4f();
                }

				Release(pImage);
                StoreColor( item, result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::CO_SWIZZLE:
        {
			OP::ColourSwizzleArgs args = Program.GetOpArgs<OP::ColourSwizzleArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.sources[0], item),
                           FScheduledOp( args.sources[1], item),
                           FScheduledOp( args.sources[2], item),
                           FScheduledOp( args.sources[3], item) );
                break;

            case 1:
            {
				FVector4f result;

                for (int32 t=0;t<MUTABLE_OP_MAX_SWIZZLE_CHANNELS;++t)
                {
                    if ( args.sources[t] )
                    {
                        FVector4f p = LoadColor( FCacheAddress(args.sources[t],item) );
                        result[t] = p[ args.sourceChannels[t] ];
                    }
                }

                StoreColor( item, result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::CO_FROMSCALARS:
        {
			OP::ColourFromScalarsArgs args = Program.GetOpArgs<OP::ColourFromScalarsArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.v[0], item),
                           FScheduledOp( args.v[1], item),
                           FScheduledOp( args.v[2], item),
                           FScheduledOp( args.v[3], item));
                break;

            case 1:
            {
				FVector4f Result = FVector4f(0, 0, 0, 1);

				for (int32 t = 0; t < MUTABLE_OP_MAX_SWIZZLE_CHANNELS; ++t)
				{
					if (args.v[t])
					{
						Result[t] = LoadScalar(FCacheAddress(args.v[t], item));
					}
				}

                StoreColor( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::CO_ARITHMETIC:
        {
			OP::ArithmeticArgs args = Program.GetOpArgs<OP::ArithmeticArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.a, item),
                           FScheduledOp( args.b, item));
                break;

            case 1:
            {
				EOpType otype = Program.GetOpType( args.a );
                DATATYPE dtype = GetOpDataType( otype );
                check( dtype == DT_COLOUR );
                otype = Program.GetOpType( args.b );
                dtype = GetOpDataType( otype );
                check( dtype == DT_COLOUR );
				FVector4f a = args.a ? LoadColor( FCacheAddress( args.a, item ) )
                                 : FVector4f( 0, 0, 0, 0 );
				FVector4f b = args.b ? LoadColor( FCacheAddress( args.b, item ) )
                                 : FVector4f( 0, 0, 0, 0 );

				FVector4f result = FVector4f(0,0,0,0);
                switch (args.operation)
                {
                case OP::ArithmeticArgs::ADD:
                    result = a + b;
                    break;

                case OP::ArithmeticArgs::MULTIPLY:
                    result = a * b;
                    break;

                case OP::ArithmeticArgs::SUBTRACT:
                    result = a - b;
                    break;

                case OP::ArithmeticArgs::DIVIDE:
                    result = a / b;
                    break;

                default:
                    checkf(false, TEXT("Arithmetic operation not implemented."));
                    break;
                }

                StoreColor( item, result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        default:
            check( false );
            break;
        }
    }


    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Projector(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
        MUTABLE_CPUPROFILER_SCOPE(RunCode_Projector);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::PR_CONSTANT:
        {
			OP::ResourceConstantArgs args = Program.GetOpArgs<OP::ResourceConstantArgs>(item.At);
            FProjector Result = Program.ConstantProjectors[args.value];
            StoreProjector( item, Result );
            break;
        }

        case EOpType::PR_PARAMETER:
        {
			OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>(item.At);
			TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex( item, pParams, pModel, args.variable );
            FProjector Result = pParams->GetPrivate()->GetProjectorValue(args.variable,Index.Get());

            // The type cannot be changed, take it from the default value
            const FProjector& def = Program.Parameters[args.variable].DefaultValue.Get<FParamProjectorType>();
            Result.type = def.type;

            StoreProjector( item, Result );
            break;
        }

        default:
            check( false );
            break;
        }
    }

    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Matrix(const FScheduledOp& item, const FParameters* pParams, const FModel* pModel )
    {
		MUTABLE_CPUPROFILER_SCOPE(RunCode_Transform);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);

		switch ( type )
		{
		case EOpType::MA_CONSTANT:
			{
				OP::MatrixConstantArgs args = Program.GetOpArgs<OP::MatrixConstantArgs>(item.At);
				StoreMatrix( item, Program.ConstantMatrices[args.value] );
				break;
			}

		case EOpType::MA_PARAMETER:
			{
				OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>(item.At);
				TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex( item, pParams, pModel, args.variable );
				FMatrix44f Value;
				pParams->GetMatrixValue( args.variable, Value, Index.Get());
				StoreMatrix( item, Value );
				break;
			}
		}
    }


    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode_Layout(const FScheduledOp& item, const FModel* pModel )
    {
        //MUTABLE_CPUPROFILER_SCOPE(RunCode_Layout);

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
        switch (type)
        {

        case EOpType::LA_CONSTANT:
        {
			OP::ResourceConstantArgs args = Program.GetOpArgs<OP::ResourceConstantArgs>(item.At);
            check( args.value < (uint32)pModel->GetPrivate()->Program.ConstantLayouts.Num() );

            TSharedPtr<const FLayout> Result = Program.ConstantLayouts
                    [ args.value ];
            StoreLayout( item, Result );
            break;
        }

        case EOpType::LA_MERGE:
        {
			OP::LayoutMergeArgs args = Program.GetOpArgs<OP::LayoutMergeArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.Base, item),
                           FScheduledOp( args.Added, item) );
                break;

            case 1:
            {
                TSharedPtr<const FLayout> pA = LoadLayout( FCacheAddress(args.Base,item) );
                TSharedPtr<const FLayout> pB = LoadLayout( FCacheAddress(args.Added,item) );

                TSharedPtr<const FLayout> Result;

                if (pA && pB)
                {
					Result = LayoutMerge(pA.Get(),pB.Get());
                }
                else if (pA)
                {
                    Result = pA->Clone();
                }
                else if (pB)
                {
                    Result = pB->Clone();
                }

                StoreLayout( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

        case EOpType::LA_PACK:
        {
			OP::LayoutPackArgs args = Program.GetOpArgs<OP::LayoutPackArgs>(item.At);
            switch (item.Stage)
            {
            case 0:
                    AddOp( FScheduledOp( item.At, item, 1),
                           FScheduledOp( args.Source, item) );
                break;

            case 1:
            {
                TSharedPtr<const FLayout> Source = LoadLayout( FCacheAddress(args.Source,item) );

				TSharedPtr<FLayout> Result;

				if (Source)
				{
					Result = Source->Clone();

					LayoutPack3(Result.Get(), Source.Get() );
				}

                StoreLayout( item, Result );
                break;
            }

            default:
                check(false);
            }

            break;
        }

		case EOpType::LA_FROMMESH:
		{
			OP::LayoutFromMeshArgs args = Program.GetOpArgs<OP::LayoutFromMeshArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
				AddOp(FScheduledOp(item.At, item, 1),
					FScheduledOp(args.Mesh, item));
				break;

			case 1:
			{
				TSharedPtr<const FMesh> Mesh = LoadMesh(FCacheAddress(args.Mesh, item));

				TSharedPtr<const FLayout> Result = LayoutFromMesh_RemoveBlocks(Mesh.Get(), args.LayoutIndex);

				Release(Mesh);
				StoreLayout(item, Result);
				break;
			}

			default:
				check(false);
			}

			break;
		}

		case EOpType::LA_REMOVEBLOCKS:
		{
			OP::LayoutRemoveBlocksArgs args = Program.GetOpArgs<OP::LayoutRemoveBlocksArgs>(item.At);
			switch (item.Stage)
			{
			case 0:
				AddOp(FScheduledOp(item.At, item, 1),
					FScheduledOp(args.Source, item),
					FScheduledOp(args.ReferenceLayout, item));
				break;

			case 1:
			{
				TSharedPtr<const FLayout> Source = LoadLayout(FCacheAddress(args.Source, item));
				TSharedPtr<const FLayout> ReferenceLayout = LoadLayout(FCacheAddress(args.ReferenceLayout, item));

				TSharedPtr<const FLayout> Result;

				if (Source && ReferenceLayout)
				{
					Result = LayoutRemoveBlocks(Source.Get(), ReferenceLayout.Get());
				}
				else if (Source)
				{
					Result = Source;
				}

				StoreLayout(item, Result);
				break;
			}

			default:
				check(false);
			}

			break;
		}

        default:
            // Operation not implemented
            check( false );
            break;
        }
    }


    //---------------------------------------------------------------------------------------------
    void CodeRunner::RunCode( const FScheduledOp& item, const FParameters* pParams, const TSharedPtr<const FModel>& InModel, uint32 lodMask)
    {
		//UE_LOG( LogMutableCore, Log, TEXT("Running :%5d , %d "), item.At, item.Stage );
		check( item.Type == FScheduledOp::EType::Full );

		const FModel* pModel = InModel.Get();
		
		const FProgram& Program = pModel->GetPrivate()->Program;

		EOpType type = Program.GetOpType(item.At);
		//UE_LOG(LogMutableCore, Log, TEXT("Running :%5d , %d, of type %d "), item.At, item.Stage, type);

		// Very spammy, for debugging purposes.
		//if (System)
		//{
		//	System->WorkingMemoryManager.LogWorkingMemory( this );
		//}

		switch ( type )
        {
        case EOpType::NONE:
            break;

        case EOpType::NU_CONDITIONAL:
        case EOpType::SC_CONDITIONAL:
        case EOpType::CO_CONDITIONAL:
        case EOpType::IM_CONDITIONAL:
        case EOpType::ME_CONDITIONAL:
        case EOpType::LA_CONDITIONAL:
        case EOpType::IN_CONDITIONAL:
		case EOpType::ED_CONDITIONAL:
            RunCode_Conditional(item, pModel);
            break;

        case EOpType::ME_CONSTANT:
		case EOpType::IM_CONSTANT:
		case EOpType::ED_CONSTANT:
            RunCode_ConstantResource(item, pModel);
            break;

        case EOpType::NU_SWITCH:
        case EOpType::SC_SWITCH:
        case EOpType::CO_SWITCH:
        case EOpType::IM_SWITCH:
        case EOpType::ME_SWITCH:
        case EOpType::LA_SWITCH:
        case EOpType::IN_SWITCH:
		case EOpType::ED_SWITCH:
            RunCode_Switch(item, pModel);
            break;

        case EOpType::IN_ADDMESH:
        case EOpType::IN_ADDIMAGE:
            RunCode_InstanceAddResource(item, InModel, pParams);
            break;

		default:
		{
			DATATYPE DataType = GetOpDataType(type);
			switch (DataType)
			{
			case DT_INSTANCE:
				RunCode_Instance(item, pModel, lodMask);
				break;

			case DT_MESH:
				RunCode_Mesh(item, pModel);
				break;

			case DT_IMAGE:
				RunCode_Image(item, pParams, pModel);
				break;

			case DT_LAYOUT:
				RunCode_Layout(item, pModel);
				break;

			case DT_BOOL:
				RunCode_Bool(item, pParams, pModel);
				break;

			case DT_SCALAR:
				RunCode_Scalar(item, pParams, pModel);
				break;

			case DT_STRING:
				RunCode_String(item, pParams, pModel);
				break;

			case DT_INT:
				RunCode_Int(item, pParams, pModel);
				break;

			case DT_PROJECTOR:
				RunCode_Projector(item, pParams, pModel);
				break;

			case DT_COLOUR:
				RunCode_Colour(item, pParams, pModel);
				break;

			case DT_MATRIX:
				RunCode_Matrix(item, pParams, pModel);
				break;
				
			default:
				check(false);
				break;
			}
			break;
		}

        }
    }

	//---------------------------------------------------------------------------------------------
	void CodeRunner::RunCodeImageDesc(const FScheduledOp& Item, const FParameters* pParams, const FModel* pModel,  uint32 lodMask )
	{
		MUTABLE_CPUPROFILER_SCOPE(RunCodeImageDesc);

		check(Item.Type == FScheduledOp::EType::ImageDesc);

		// Add the result heap address if not present.
		if (HeapImageDesc.Num() == 0)
		{
			HeapImageDesc.AddDefaulted();
		}

		// Item.CustomState can point to HeapData or HeapImageDesc depending on the operation.
		// Can not check here. Assume access to the arrays will do the check. 
		// We could set the Item.CustomState highest bit to distinguish if needed.
		//check((int32)Item.CustomState < HeapImageDesc.Num());

		const FProgram& Program = Model->GetPrivate()->Program;

		EOpType Type = Program.GetOpType(Item.At);
		switch (Type)
		{

		case EOpType::IM_CONSTANT:
		{
			check(Item.Stage == 0);
			OP::ResourceConstantArgs Args = Program.GetOpArgs<OP::ResourceConstantArgs>(Item.At);
			int32 ImageIndex = Args.value;

			FExtendedImageDesc& Result = HeapImageDesc[Item.CustomState];

			Result.m_format = Program.ConstantImages[ImageIndex].ImageFormat;
			Result.m_size[0] = Program.ConstantImages[ImageIndex].ImageSizeX;
			Result.m_size[1] = Program.ConstantImages[ImageIndex].ImageSizeY;
			Result.m_lods = Program.ConstantImages[ImageIndex].LODCount;

			int32 LODIndexIndex = Program.ConstantImages[ImageIndex].FirstIndex;
			int32 LODIndex = 0;
			for (; LODIndex < Result.m_lods; ++LODIndex)
			{
				const int32 CurrentIndexIndex = LODIndexIndex + LODIndex;
				const FConstantResourceIndex CurrentIndex = Program.ConstantImageLODIndices[CurrentIndexIndex];

				bool bIsLODAvailable = false;
				if (!CurrentIndex.Streamable)
				{
					bIsLODAvailable = true;
				}
				else
				{
					uint32 RomId = CurrentIndex.Index;
					bIsLODAvailable = System->StreamInterface->DoesBlockExist(pModel, RomId);
				}

				if (bIsLODAvailable)
				{
					break;
				}
			}

			Result.FirstLODAvailable = LODIndex;

			StoreValidDesc(Item);
			break;
		}

		case EOpType::IM_PARAMETER:
		{
			check(Item.Stage == 0);

			OP::ParameterArgs Args = Program.GetOpArgs<OP::ParameterArgs>(Item.At);
			FName Id = pParams->GetImageValue(Args.variable);
			HeapImageDesc[Item.CustomState] = GetExternalImageDesc(Id);
			StoreValidDesc(Item);
			break;
		}

		case EOpType::IM_REFERENCE:
		{
			check(Item.Stage == 0);

			OP::ResourceReferenceArgs Args = Program.GetOpArgs<OP::ResourceReferenceArgs>(Item.At);
			FExtendedImageDesc& Result = HeapImageDesc[Item.CustomState];
			Result = FExtendedImageDesc{ Args.ImageDesc, 0 };

			StoreValidDesc(Item);
			break;
		}

		case EOpType::IM_CONDITIONAL:
		{
			OP::ConditionalArgs Args = Program.GetOpArgs<OP::ConditionalArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				// We need to run the full condition result
				FScheduledOp FullConditionOp(Args.condition, Item);
				FullConditionOp.Type = FScheduledOp::EType::Full;

				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), FullConditionOp);
				break;
			}

			case 1:
			{
				bool bValue = LoadBool(FCacheAddress(Args.condition, Item.ExecutionIndex, Item.ExecutionOptions));
				OP::ADDRESS ResultAt = bValue ? Args.yes : Args.no;

				AddOp(FScheduledOp(Item.At, Item, 2, Item.CustomState), 
						FScheduledOp(ResultAt, Item, 0, Item.CustomState));
				break;
			}

			case 2: StoreValidDesc(Item); break;
			default: check(false);
			}
			break;
		}

		case EOpType::IM_SWITCH:
		{
			const uint8* Data = Program.GetOpArgsPointer(Item.At);
		
			OP::ADDRESS VarAddress;
			FMemory::Memcpy(&VarAddress, Data, sizeof(OP::ADDRESS));
			Data += sizeof(OP::ADDRESS);

			OP::ADDRESS DefAddress;
			FMemory::Memcpy(&DefAddress, Data, sizeof(OP::ADDRESS));
			Data += sizeof(OP::ADDRESS);

			uint32 CaseCount;
			FMemory::Memcpy(&CaseCount, Data, sizeof(uint32));
			Data += sizeof(uint32);
	
			switch (Item.Stage)
			{
			case 0:
			{
				if (VarAddress)
				{
					// We need to run the full condition result
					FScheduledOp FullVariableOp(VarAddress, Item);
					FullVariableOp.Type = FScheduledOp::EType::Full;
					AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), FullVariableOp);
				}
				else
				{
					StoreValidDesc(Item);
				}
				break;
			}

			case 1:
			{
				// Get the variable result
				int32 Var = LoadInt(FCacheAddress(VarAddress, Item));

				OP::ADDRESS ValueAt = DefAddress;
				for (uint32 C = 0; C < CaseCount; ++C)
				{
					int32 Condition;
					FMemory::Memcpy(&Condition, Data, sizeof(int32));
					Data += sizeof(int32);
					
					OP::ADDRESS At;
					FMemory::Memcpy(&At, Data, sizeof(OP::ADDRESS));
					Data += sizeof(OP::ADDRESS);

					if (At && Var == (int32)Condition)
					{
						ValueAt = At;
						break;
					}
				}

				AddOp(FScheduledOp(Item.At, Item, 2, Item.CustomState),
						FScheduledOp(ValueAt, Item, 0, Item.CustomState));

				break;
			}

			case 2: StoreValidDesc(Item); break;
			default: check(false); break;
			}
			break;
		}

		case EOpType::IM_LAYERCOLOUR:
		{
			OP::ImageLayerColourArgs Args = Program.GetOpArgs<OP::ImageLayerColourArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				FScheduledOpData ResultArrayData;
				ResultArrayData.ReturnArray.ReturnAddress = Item.CustomState;
				ResultArrayData.ReturnArray.Begin = HeapImageDesc.Num();
				ResultArrayData.ReturnArray.Num = 2;

				HeapImageDesc.AddDefaulted(ResultArrayData.ReturnArray.Num);

				int32 ResultArrayAddress = HeapData.Add(ResultArrayData);

				AddOp(FScheduledOp(Item.At, Item, 1, ResultArrayAddress), 
						FScheduledOp(Args.base, Item, 0, ResultArrayData.ReturnArray.Begin + 0),
						FScheduledOp(Args.mask, Item, 0, ResultArrayData.ReturnArray.Begin + 1));

				break;
			}
			case 1:
			{
				FScheduledOpData ResultArrayData = HeapData[Item.CustomState];
				TArrayView<FExtendedImageDesc> DepResults(
						HeapImageDesc.GetData() + ResultArrayData.ReturnArray.Begin, 
						ResultArrayData.ReturnArray.Num);
				
				check(DepResults.Num() == 2);
	
				FExtendedImageDesc& BaseImageDesc = DepResults[0];
				FExtendedImageDesc& MaskImageDesc = DepResults[1];

				FExtendedImageDesc& Result = HeapImageDesc[ResultArrayData.ReturnArray.ReturnAddress]; 
				Result = BaseImageDesc;

				Result.FirstLODAvailable = FMath::Max(
							Result.FirstLODAvailable, MaskImageDesc.FirstLODAvailable);

				StoreValidDesc(Item); 

				break;
			}
			default: check(false);
			}
			break;
		}

		case EOpType::IM_LAYER:
		{
			OP::ImageLayerArgs Args = Program.GetOpArgs<OP::ImageLayerArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				FScheduledOpData ResultArrayData;
				ResultArrayData.ReturnArray.ReturnAddress = Item.CustomState;
				ResultArrayData.ReturnArray.Begin = HeapImageDesc.Num();
				ResultArrayData.ReturnArray.Num = 3;

				HeapImageDesc.AddDefaulted(ResultArrayData.ReturnArray.Num);

				int32 ResultArrayAddress = HeapData.Add(ResultArrayData);

				AddOp(FScheduledOp(Item.At, Item, 1, ResultArrayAddress), 
						FScheduledOp(Args.base, Item, 0, ResultArrayData.ReturnArray.Begin + 0),
						FScheduledOp(Args.mask, Item, 0, ResultArrayData.ReturnArray.Begin + 1),
						FScheduledOp(Args.blended, Item, 0, ResultArrayData.ReturnArray.Begin + 2));
				break;
			}
			case 1:
			{
				FScheduledOpData ResultArrayData = HeapData[Item.CustomState];
				TArrayView<FExtendedImageDesc> DepResults(
						HeapImageDesc.GetData() + ResultArrayData.ReturnArray.Begin, 
						ResultArrayData.ReturnArray.Num);
				
				check(DepResults.Num() == 3);
	
				FExtendedImageDesc& BaseImageDesc = DepResults[0];
				FExtendedImageDesc& MaskImageDesc = DepResults[1];
				FExtendedImageDesc& BlendedImageDesc = DepResults[2];

				FExtendedImageDesc& Result = HeapImageDesc[ResultArrayData.ReturnArray.ReturnAddress]; 
				Result = BaseImageDesc;

				Result.FirstLODAvailable = FMath::Max3(
							Result.FirstLODAvailable, 
							MaskImageDesc.FirstLODAvailable,
							BlendedImageDesc.FirstLODAvailable);

				StoreValidDesc(Item); 
				break;
			}
			default: check(false);
			}
			break;
		}

		case EOpType::IM_MULTILAYER:
		{
			OP::ImageMultiLayerArgs Args = Program.GetOpArgs<OP::ImageMultiLayerArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				//TODO: For now multilayer operations will only check the base to get the descriptor.
				// but all iterations should be checked for available mips. 
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.base, Item, 0, Item.CustomState));
				break;
			}
			case 1: StoreValidDesc(Item); break;
			default: check(false);
			}
			break;
		}

		case EOpType::IM_NORMALCOMPOSITE:
		{
			OP::ImageNormalCompositeArgs Args = Program.GetOpArgs<OP::ImageNormalCompositeArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0: 
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.base, Item, 0, Item.CustomState)); 
				break;
			}
			case 1: StoreValidDesc(Item); break;
			default: check(false);
			}
			break;
		}

		case EOpType::IM_PIXELFORMAT:
		{
			OP::ImagePixelFormatArgs Args = Program.GetOpArgs<OP::ImagePixelFormatArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.source, Item, 0, Item.CustomState));
				break;

			case 1:
			{
				// Update directly in the heap
				EImageFormat OldFormat = HeapImageDesc[Item.CustomState].m_format;
				EImageFormat NewFormat = Args.format;
				if (Args.formatIfAlpha != EImageFormat::None
					&&
					GetImageFormatData(OldFormat).Channels > 3)
				{
					NewFormat = Args.formatIfAlpha;
				}
				HeapImageDesc[Item.CustomState].m_format = NewFormat;				
				StoreValidDesc(Item);
				break;
			}

			default:
				check(false);
			}

			break;
		}

		case EOpType::IM_MIPMAP:
		{
			OP::ImageMipmapArgs Args = Program.GetOpArgs<OP::ImageMipmapArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.source, Item, 0, Item.CustomState));
				break;

			case 1:
			{
				// Somewhat synched with Full op execution code.
				FExtendedImageDesc BaseDesc = HeapImageDesc[Item.CustomState];
				int32 LevelCount = Args.levels;
				int32 MaxLevelCount = FImage::GetMipmapCount(BaseDesc.m_size[0], BaseDesc.m_size[1]);
				if (LevelCount == 0)
				{
					LevelCount = MaxLevelCount;
				}
				else if (LevelCount > MaxLevelCount)
				{
					// If code generation is smart enough, this should never happen.
					// \todo But apparently it does, sometimes.
					LevelCount = MaxLevelCount;
				}

				// At least keep the levels we already have.
				int32 StartLevel = BaseDesc.m_lods;
				LevelCount = FMath::Max(StartLevel, LevelCount);

				// Update result.
				HeapImageDesc[Item.CustomState].m_lods = LevelCount;
				StoreValidDesc(Item);
				break;
			}

			default:
				check(false);
			}
			break;
		}

		case EOpType::IM_RESIZE:
		{
			OP::ImageResizeArgs Args = Program.GetOpArgs<OP::ImageResizeArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.source, Item, 0, Item.CustomState));
				break;

			case 1:
				HeapImageDesc[Item.CustomState].m_size[0] = Args.size[0];
				HeapImageDesc[Item.CustomState].m_size[1] = Args.size[1];
				StoreValidDesc(Item);
				break;

			default:
				check(false);
			}
			break;
		}

		case EOpType::IM_RESIZELIKE:
		{
			OP::ImageResizeLikeArgs Args = Program.GetOpArgs<OP::ImageResizeLikeArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				FScheduledOpData ResultArrayData;
				ResultArrayData.ReturnArray.ReturnAddress = Item.CustomState;
				ResultArrayData.ReturnArray.Begin = HeapImageDesc.Num();
				ResultArrayData.ReturnArray.Num = 2;

				HeapImageDesc.AddDefaulted(ResultArrayData.ReturnArray.Num);

				int32 ResultArrayAddress = HeapData.Add(ResultArrayData);

				AddOp(FScheduledOp(Item.At, Item, 1, ResultArrayAddress), 
						FScheduledOp(Args.source, Item, 0, ResultArrayData.ReturnArray.Begin + 0),
						FScheduledOp(Args.sizeSource, Item, 0, ResultArrayData.ReturnArray.Begin + 1));

				break;
			}

			case 1:
			{
				FScheduledOpData ResultArrayData = HeapData[Item.CustomState];
				TArrayView<FExtendedImageDesc> DepResults(
						HeapImageDesc.GetData() + ResultArrayData.ReturnArray.Begin, 
						ResultArrayData.ReturnArray.Num);
				
				check(DepResults.Num() == 2);
	
				FExtendedImageDesc& SourceImageDesc = DepResults[0];
				FExtendedImageDesc& SizeImageDesc = DepResults[1];

				FExtendedImageDesc& Result = HeapImageDesc[ResultArrayData.ReturnArray.ReturnAddress]; 
				Result = SourceImageDesc;
				Result.m_size = SizeImageDesc.m_size;

				StoreValidDesc(Item);
				break;
			}

			default:
				check(false);
			}

			break;
		}

		case EOpType::IM_RESIZEREL:
		{
			OP::ImageResizeRelArgs Args = Program.GetOpArgs<OP::ImageResizeRelArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.source, Item, 0, Item.CustomState));
				break;

			case 1:
			{
				FExtendedImageDesc& ResultAndBaseDesc = HeapImageDesc[Item.CustomState];
				FImageSize DestSize(
					uint16(ResultAndBaseDesc.m_size[0] * Args.factor[0] + 0.5f),
					uint16(ResultAndBaseDesc.m_size[1] * Args.factor[1] + 0.5f));
				ResultAndBaseDesc.m_size = DestSize;
				StoreValidDesc(Item);
				break;
			}

			default:
				check(false);
			}

			break;
		}

		case EOpType::IM_BLANKLAYOUT:
		{
			OP::ImageBlankLayoutArgs Args = Program.GetOpArgs<OP::ImageBlankLayoutArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				// We need to run the full layout
				FScheduledOp FullLayoutOp(Args.layout, Item);
				FullLayoutOp.Type = FScheduledOp::EType::Full;
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), FullLayoutOp);
				break;
			}

			case 1:
			{
				TSharedPtr<const FLayout> pLayout = LoadLayout(FCacheAddress(Args.layout, Item));

				FIntPoint SizeInBlocks = pLayout->GetGridSize();
				FIntPoint BlockSizeInPixels(Args.blockSize[0], Args.blockSize[1]);
				FIntPoint ImageSizeInPixels = SizeInBlocks * BlockSizeInPixels;

				FExtendedImageDesc& ResultAndBaseDesc = HeapImageDesc[Item.CustomState];
				FImageSize DestSize(uint16(ImageSizeInPixels.X), uint16(ImageSizeInPixels.Y));
				ResultAndBaseDesc.m_size = DestSize;
				ResultAndBaseDesc.m_format = Args.format;
				
				if (Args.generateMipmaps)
				{
					if (Args.mipmapCount == 0)
					{
						ResultAndBaseDesc.m_lods = FImage::GetMipmapCount(ImageSizeInPixels.X, ImageSizeInPixels.Y);
					}
					else
					{
						ResultAndBaseDesc.m_lods = Args.mipmapCount;
					}
				}
				StoreValidDesc(Item);
				break;
			}

			default:
				check(false);
			}

			break;
		}

		case EOpType::IM_COMPOSE:
		{
			OP::ImageComposeArgs Args = Program.GetOpArgs<OP::ImageComposeArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0: 
			{
				FScheduledOpData ResultArrayData;
				ResultArrayData.ReturnArray.ReturnAddress = Item.CustomState;
				ResultArrayData.ReturnArray.Begin = HeapImageDesc.Num();
				ResultArrayData.ReturnArray.Num = 2;

				HeapImageDesc.AddDefaulted(ResultArrayData.ReturnArray.Num);

				int32 ResultArrayAddress = HeapData.Add(ResultArrayData);

				AddOp(FScheduledOp(Item.At, Item, 1, ResultArrayAddress), 
						FScheduledOp(Args.base, Item, 0, ResultArrayData.ReturnArray.Begin + 0),
						FScheduledOp(Args.blockImage, Item, 0, ResultArrayData.ReturnArray.Begin + 1));

				break;
			} 
			case 1:
			{
				FScheduledOpData ResultArrayData = HeapData[Item.CustomState];
				TArrayView<FExtendedImageDesc> DepResults(
						HeapImageDesc.GetData() + ResultArrayData.ReturnArray.Begin, 
						ResultArrayData.ReturnArray.Num);
				
				check(DepResults.Num() == 2);
	
				FExtendedImageDesc& BaseImageDesc = DepResults[0];
				FExtendedImageDesc& BlockImageDesc = DepResults[1];

				FExtendedImageDesc& Result = HeapImageDesc[ResultArrayData.ReturnArray.ReturnAddress]; 
				Result = BaseImageDesc;
				Result.FirstLODAvailable = 
						FMath::Max(BaseImageDesc.FirstLODAvailable, BlockImageDesc.FirstLODAvailable);

				StoreValidDesc(Item); 
				break;
			}
			default: check(false);
			}
			break;
		}

		case EOpType::IM_INTERPOLATE:
		{
			OP::ImageInterpolateArgs Args = Program.GetOpArgs<OP::ImageInterpolateArgs>(Item.At);

			int32 NumImages = 0;
			for (; NumImages < MUTABLE_OP_MAX_INTERPOLATE_COUNT; ++NumImages)
			{
				if (!Args.targets[NumImages])
				{
					break;
				}
			}

			switch (Item.Stage)
			{
			case 0: 
			{
				FScheduledOpData ResultArrayData;
				ResultArrayData.ReturnArray.ReturnAddress = Item.CustomState;
				ResultArrayData.ReturnArray.Begin = HeapImageDesc.Num();
				ResultArrayData.ReturnArray.Num = NumImages;

				HeapImageDesc.AddDefaulted(ResultArrayData.ReturnArray.Num);
				int32 ResultArrayAddress = HeapData.Add(ResultArrayData);

				TArray<FScheduledOp, TInlineAllocator<MUTABLE_OP_MAX_INTERPOLATE_COUNT>> Deps;

				for (int32 Index = 0; Index < NumImages; ++Index)
				{
					Deps.Add(FScheduledOp(Args.targets[Index], Item, 0, ResultArrayData.ReturnArray.Begin + Index));
				}

				AddOp(FScheduledOp(Item.At, Item, 1, ResultArrayAddress), Deps); 
				break;
			}
			case 1: 
			{
				FScheduledOpData ResultArrayData = HeapData[Item.CustomState];
				TArrayView<FExtendedImageDesc> DepResults(
						HeapImageDesc.GetData() + ResultArrayData.ReturnArray.Begin, 
						ResultArrayData.ReturnArray.Num);
				
				check(DepResults.Num() == NumImages && NumImages > 0);

				FExtendedImageDesc& Result = HeapImageDesc[ResultArrayData.ReturnArray.ReturnAddress]; 
				Result = DepResults[0];

				for (const FExtendedImageDesc& ResultImageDesc : DepResults)
				{
					Result.FirstLODAvailable = FMath::Max(Result.FirstLODAvailable, ResultImageDesc.FirstLODAvailable);
				}

				StoreValidDesc(Item); break;
			}
			default: check(false);
			}
			break;
		}

		case EOpType::IM_SATURATE:
		{
			OP::ImageSaturateArgs Args = Program.GetOpArgs<OP::ImageSaturateArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0: 
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.base, Item, 0, Item.CustomState)); 
				break;
			}
			case 1: StoreValidDesc(Item); break;
			default: check(false);
			}
			break;
		}

		case EOpType::IM_LUMINANCE:
		{
			OP::ImageLuminanceArgs Args = Program.GetOpArgs<OP::ImageLuminanceArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.base, Item, 0, Item.CustomState));
				break;
			}
			case 1:
				HeapImageDesc[Item.CustomState].m_format = EImageFormat::L_UByte;
				StoreValidDesc(Item);
				break;

			default:
				check(false);
			}

			break;
		}

		case EOpType::IM_SWIZZLE:
		{
			OP::ImageSwizzleArgs Args = Program.GetOpArgs<OP::ImageSwizzleArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				FScheduledOpData ResultArrayData;
				ResultArrayData.ReturnArray.ReturnAddress = Item.CustomState;
				ResultArrayData.ReturnArray.Begin = HeapImageDesc.Num();
				ResultArrayData.ReturnArray.Num = 4;

				HeapImageDesc.AddDefaulted(ResultArrayData.ReturnArray.Num);

				int32 ResultArrayAddress = HeapData.Add(ResultArrayData);

				AddOp(FScheduledOp(Item.At, Item, 1, ResultArrayAddress), 
						FScheduledOp(Args.sources[0], Item, 0, ResultArrayData.ReturnArray.Begin + 0),
						FScheduledOp(Args.sources[1], Item, 0, ResultArrayData.ReturnArray.Begin + 1),
						FScheduledOp(Args.sources[2], Item, 0, ResultArrayData.ReturnArray.Begin + 2),
						FScheduledOp(Args.sources[3], Item, 0, ResultArrayData.ReturnArray.Begin + 3));
				break;
			}
			case 1:
			{
				FScheduledOpData ResultArrayData = HeapData[Item.CustomState];
				TArrayView<FExtendedImageDesc> DepResults(
						HeapImageDesc.GetData() + ResultArrayData.ReturnArray.Begin, 
						ResultArrayData.ReturnArray.Num);
				
				check(DepResults.Num() == 4);
	
				FExtendedImageDesc& Result = HeapImageDesc[ResultArrayData.ReturnArray.ReturnAddress];

				int32 FirstValidSourceIndex = 0;
				for (; FirstValidSourceIndex < 4; ++FirstValidSourceIndex)
				{
					if (Args.sources[FirstValidSourceIndex])
					{
						Result = DepResults[FirstValidSourceIndex];
						break;
					}
				}
				Result.m_format = Args.format;
				
				for (int32 Index = FirstValidSourceIndex + 1; Index < 4; ++Index)
				{
					if (Args.sources[Index])
					{
						Result.FirstLODAvailable = FMath::Max(Result.FirstLODAvailable, DepResults[Index].FirstLODAvailable);
					}
				}

				StoreValidDesc(Item);
				break;
			}
			default:
				check(false);
			}

			break;
		}

		case EOpType::IM_COLOURMAP:
		{
			OP::ImageColourMapArgs Args = Program.GetOpArgs<OP::ImageColourMapArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0: 
			{	
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.base, Item, 0, Item.CustomState));
				break;
			}
			case 1: StoreValidDesc(Item); break;
			default: check(false);
			}
			break;
		}

		case EOpType::IM_GRADIENT:
		{
			OP::ImageGradientArgs Args = Program.GetOpArgs<OP::ImageGradientArgs>(Item.At);
			HeapImageDesc[Item.CustomState].m_size[0] = Args.size[0];
			HeapImageDesc[Item.CustomState].m_size[1] = Args.size[1];
			HeapImageDesc[Item.CustomState].m_lods = 1;
			HeapImageDesc[Item.CustomState].m_format = EImageFormat::RGB_UByte;
			StoreValidDesc(Item);
			break;
		}

		case EOpType::IM_BINARISE:
		{
			OP::ImageBinariseArgs Args = Program.GetOpArgs<OP::ImageBinariseArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.base, Item, 0, Item.CustomState));
				break;
			}
			case 1:
			{
				HeapImageDesc[Item.CustomState].m_format = EImageFormat::L_UByte;
				StoreValidDesc(Item);
				break;
			}
			default:
				check(false);
			}
			break;
		}

		case EOpType::IM_INVERT:
		{
			OP::ImageInvertArgs Args = Program.GetOpArgs<OP::ImageInvertArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0: 
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.base, Item, 0, Item.CustomState)); 
				break;
			}
			case 1: StoreValidDesc(Item); break;
			default: check(false);
			}
			break;
		}

		case EOpType::IM_PLAINCOLOUR:
		{
			OP::ImagePlainColourArgs Args = Program.GetOpArgs<OP::ImagePlainColourArgs>(Item.At);
			HeapImageDesc[Item.CustomState].m_size[0] = Args.size[0];
			HeapImageDesc[Item.CustomState].m_size[1] = Args.size[1];
			HeapImageDesc[Item.CustomState].m_lods = Args.LODs;
			HeapImageDesc[Item.CustomState].m_format = Args.format;
			StoreValidDesc(Item);
			break;
		}

		case EOpType::IM_CROP:
		{
			OP::ImageCropArgs Args = Program.GetOpArgs<OP::ImageCropArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.source, Item, 0, Item.CustomState));
				break;
			}
			case 1:
			{
				HeapImageDesc[Item.CustomState].m_size[0] = Args.sizeX;
				HeapImageDesc[Item.CustomState].m_size[1] = Args.sizeY;
				HeapImageDesc[Item.CustomState].m_lods = 1;
				StoreValidDesc(Item);
				break;
			}
			default:
				check(false);
			}
			break;
		}

		case EOpType::IM_PATCH:
		{
			OP::ImagePatchArgs Args = Program.GetOpArgs<OP::ImagePatchArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0: 
			{
				FScheduledOpData ResultArrayData;
				ResultArrayData.ReturnArray.ReturnAddress = Item.CustomState;
				ResultArrayData.ReturnArray.Begin = HeapImageDesc.Num();
				ResultArrayData.ReturnArray.Num = 2;

				HeapImageDesc.AddDefaulted(ResultArrayData.ReturnArray.Num);

				int32 ResultArrayAddress = HeapData.Add(ResultArrayData);

				AddOp(FScheduledOp(Item.At, Item, 1, ResultArrayAddress), 
						FScheduledOp(Args.base, Item, 0, ResultArrayData.ReturnArray.Begin),
						FScheduledOp(Args.patch, Item, 0, ResultArrayData.ReturnArray.Begin + 1));
				break;
			}
			case 1: 
			{
				FScheduledOpData ResultArrayData = HeapData[Item.CustomState];
				TArrayView<FExtendedImageDesc> DepResults(
						HeapImageDesc.GetData() + ResultArrayData.ReturnArray.Begin, 
						ResultArrayData.ReturnArray.Num);
				
				check(DepResults.Num() == 2);
	
				FExtendedImageDesc& BaseImageDesc = DepResults[0];
				FExtendedImageDesc& PatchImageDesc = DepResults[1];

				FExtendedImageDesc& Result = HeapImageDesc[ResultArrayData.ReturnArray.ReturnAddress]; 
				Result = BaseImageDesc;
				Result.FirstLODAvailable = FMath::Max(Result.FirstLODAvailable, PatchImageDesc.FirstLODAvailable);

				StoreValidDesc(Item); break;
			}
			default: check(false);
			}
			break;
		}

		case EOpType::IM_RASTERMESH:
		{
			OP::ImageRasterMeshArgs Args = Program.GetOpArgs<OP::ImageRasterMeshArgs>(Item.At);
			HeapImageDesc[Item.CustomState].m_size[0] = Args.sizeX;
			HeapImageDesc[Item.CustomState].m_size[1] = Args.sizeY;
			HeapImageDesc[Item.CustomState].m_lods = 1;
			HeapImageDesc[Item.CustomState].m_format = EImageFormat::L_UByte;
			StoreValidDesc(Item);
			break;
		}

		case EOpType::IM_MAKEGROWMAP:
		{
			OP::ImageMakeGrowMapArgs Args = Program.GetOpArgs<OP::ImageMakeGrowMapArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0:
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.mask, Item, 0, Item.CustomState));
				break;
			}
			case 1:
			{
				HeapImageDesc[Item.CustomState].m_format = EImageFormat::L_UByte;
				HeapImageDesc[Item.CustomState].m_lods = 1;
				StoreValidDesc(Item);
				break;
			}
			default:
				check(false);
			}

			break;
		}

		case EOpType::IM_DISPLACE:
		{
			OP::ImageDisplaceArgs Args = Program.GetOpArgs<OP::ImageDisplaceArgs>(Item.At);
			switch (Item.Stage)
			{
			case 0: 
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState),
						FScheduledOp(Args.source, Item, 0, Item.CustomState));
				break;
			}
			case 1: StoreValidDesc(Item); break;
			default: check(false);
			}
			break;
		}

        case EOpType::IM_TRANSFORM:
        {

			OP::ImageTransformArgs Args = Program.GetOpArgs<OP::ImageTransformArgs>(Item.At);

            switch (Item.Stage)
            {
            case 0:
			{
				AddOp(FScheduledOp(Item.At, Item, 1, Item.CustomState), 
						FScheduledOp(Args.Base, Item, 0, Item.CustomState));	
                break;
			}
            case 1:
            {
				HeapImageDesc[Item.CustomState].m_lods = 1;
				HeapImageDesc[Item.CustomState].m_format = GetUncompressedFormat(HeapImageDesc[Item.CustomState].m_format);
				
				if (!(Args.SizeX == 0 && Args.SizeY == 0))
				{
					HeapImageDesc[Item.CustomState].m_size[0] = Args.SizeX;
					HeapImageDesc[Item.CustomState].m_size[1] = Args.SizeY;
				}

				StoreValidDesc(Item);
                break;
            }

            default:
                check(false);
            }

			break;
		}

		default:
			if (Type != EOpType::NONE)
			{
				// Operation not implemented
				check(false);
				HeapImageDesc[Item.CustomState] = FExtendedImageDesc();
			}
			break;
		}
	}
}
