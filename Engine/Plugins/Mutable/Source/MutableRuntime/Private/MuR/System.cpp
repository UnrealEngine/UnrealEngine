// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/System.h"

#include "CodeRunnerBegin.h"
#include "BitWriterResourceKey.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Serialization/BitWriter.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformCrt.h"
#include "HAL/PlatformMath.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "MuR/CodeRunner.h"
#include "MuR/CodeVisitor.h"
#include "MuR/Mesh.h"
#include "MuR/Model.h"
#include "MuR/ModelPrivate.h"
#include "MuR/MutableMath.h"
#include "MuR/MutableString.h"
#include "MuR/MutableTrace.h"
#include "MuR/Operations.h"
#include "MuR/Parameters.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/Platform.h"
#include "MuR/Serialisation.h"
#include "MuR/SystemPrivate.h"
#include "MuR/MutableRuntimeModule.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Trace/Detail/Channel.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "PackedNormal.h"
#include "MuR/SystemPrivate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(System)


DECLARE_STATS_GROUP(TEXT("MutableCore"), STATGROUP_MutableCore, STATCAT_Advanced);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Working Memory"), STAT_MutableWorkingMemory, STATGROUP_MutableCore);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Working Memory Excess"), STAT_MutableWorkingMemoryExcess, STATGROUP_MutableCore);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Current Memory"), STAT_MutableCurrentMemory, STATGROUP_MutableCore);

namespace 
{

bool bEnableDetailedMemoryBudgetExceededLogging = false;
static FAutoConsoleVariableRef CVarEnableDetailedMemoryBudgetExceededLogging (
	TEXT("mutable.EnableDetailedMemoryBudgetExceededLogging"),
	bEnableDetailedMemoryBudgetExceededLogging,
	TEXT("If set to true, enables a more detailed logging when memory budget is exceeded. Only for Debug and Development builds."),
	ECVF_Default);
}

namespace UE::Mutable::Private::MemoryCounters
{
	std::atomic<SSIZE_T>& FInternalMemoryCounter::Get()
	{
		static std::atomic<SSIZE_T> Counter{0};
		return Counter;
	}
}

namespace UE::Mutable::Private
{
	MUTABLE_IMPLEMENT_ENUM_SERIALISABLE(ETextureCompressionStrategy);

	TRACE_DECLARE_INT_COUNTER(MutableRuntime_LiveInstances,		TEXT("MutableRuntime/LiveInstances"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_Updates,			TEXT("MutableRuntime/Updates"));

	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemInternal,	TEXT("MutableRuntime/MemInternal"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemTemp,		TEXT("MutableRuntime/MemTemp"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemPool,		TEXT("MutableRuntime/MemPool"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemCache,		TEXT("MutableRuntime/MemCache"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemRom,		TEXT("MutableRuntime/MemRom"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemImage,		TEXT("MutableRuntime/MemImage"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemMesh,		TEXT("MutableRuntime/MemMesh"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemStream,		TEXT("MutableRuntime/MemStream"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemTotal,		TEXT("MutableRuntime/MemTotal"));
	TRACE_DECLARE_INT_COUNTER(MutableRuntime_MemBudget,		TEXT("MutableRuntime/MemBudget"));


    //---------------------------------------------------------------------------------------------
    FSystem::FSystem(const FSettings& InSettings)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

        // Choose the implementation
        m_pD = new FSystem::Private(InSettings);
    }


    //---------------------------------------------------------------------------------------------
    FSystem::~FSystem()
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemDestructor);

        check( m_pD );

        delete m_pD;
        m_pD = nullptr;
    }


    //---------------------------------------------------------------------------------------------
    FSystem::Private* FSystem::GetPrivate() const
    {
        return m_pD;
    }


    //---------------------------------------------------------------------------------------------
    FSystem::Private::Private(const FSettings& InSettings)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

        Settings = InSettings;
	
		WorkingMemoryManager.BudgetBytes = Settings.WorkingMemoryBytes;

		UpdateStats();
	}


    //---------------------------------------------------------------------------------------------
    FSystem::Private::~Private()
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemPrivateDestructor);

		// Make it explicit to try to capture metrics
        StreamInterface = nullptr;
	}


    //---------------------------------------------------------------------------------------------
    void FSystem::SetStreamingInterface(const TSharedPtr<FModelReader>& InInterface )
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
       
        m_pD->StreamInterface = InInterface;
    }


	//---------------------------------------------------------------------------------------------
	void FSystem::SetWorkingMemoryBytes(uint64 InBytes)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SetWorkingMemoryBytes);

		m_pD->WorkingMemoryManager.BudgetBytes = InBytes;
		m_pD->WorkingMemoryManager.EnsureBudgetBelow(0);

		m_pD->UpdateStats();
	}

	
	//---------------------------------------------------------------------------------------------
	void FSystem::ClearWorkingMemory()
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		// rom caches
		for (FWorkingMemoryManager::FModelCacheEntry& ModelCache : m_pD->WorkingMemoryManager.CachePerModel)
		{
			if (const TSharedPtr<const FModel> CacheModel = ModelCache.Model.Pin())
			{
				FProgram& Program = CacheModel->GetPrivate()->Program;

				for (int32 RomIndex = 0; RomIndex < Program.Roms.Num(); ++RomIndex)
				{
					Program.UnloadRom(RomIndex);
				}
			}
		}

		m_pD->WorkingMemoryManager.PooledImages.Empty();
		m_pD->WorkingMemoryManager.CacheResources.Empty();
		check(m_pD->WorkingMemoryManager.TempImages.IsEmpty());
		check(m_pD->WorkingMemoryManager.TempMeshes.IsEmpty());

		m_pD->UpdateStats();
	}


	//---------------------------------------------------------------------------------------------
	void FSystem::SetImagePixelConversionOverride(const FImageOperator::FImagePixelFormatFunc& FormatFunc)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		m_pD->ImagePixelFormatOverride = FormatFunc;
	}


    //---------------------------------------------------------------------------------------------
    FInstance::FID FSystem::NewInstance( const TSharedPtr<const FModel>& InModel,
    	const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider,
    	const TSharedPtr<FPassthroughObjectLoader>& PassthroughObjectLoader)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(NewInstance);

		FLiveInstance InstanceData;
		InstanceData.InstanceID = ++m_pD->LastInstanceID;
		InstanceData.Instance = nullptr;
		InstanceData.Model = InModel;
		InstanceData.State = -1;
		InstanceData.Cache = MakeShared<FProgramCache>();
    	InstanceData.ExternalResourceProvider = ExternalResourceProvider;
    	InstanceData.PassthroughObjectLoader = PassthroughObjectLoader;
		m_pD->WorkingMemoryManager.LiveInstances.Add(InstanceData);

		TRACE_COUNTER_SET(MutableRuntime_LiveInstances, m_pD->WorkingMemoryManager.LiveInstances.Num());

		return InstanceData.InstanceID;
	}


    void FSystem::ReuseInstance(FInstance::FID InstanceId,
    	const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider,
    	const TSharedPtr<FPassthroughObjectLoader>& PassthroughObjectLoader)
    {
    	FLiveInstance* LiveInstance = m_pD->FindLiveInstance(InstanceId);
    	check(LiveInstance);

    	LiveInstance->ExternalResourceProvider = ExternalResourceProvider;
    	LiveInstance->PassthroughObjectLoader = PassthroughObjectLoader;
    }


    //---------------------------------------------------------------------------------------------
    TManagedPtr<const FInstance> FSystem::BeginUpdate_GameThread(FInstance::FID InInstanceID,
                                     const TSharedPtr<const FParameters>& InParams,
                                     const TSharedPtr<FMeshIdRegistry>& InMeshIdRegistry,
									 const TSharedPtr<FImageIdRegistry>& InImageIdRegistry,
									 const TSharedPtr<FMaterialIdRegistry>& InMaterialIdRegistry,
									 const TSharedPtr<FSkeletalMeshIdRegistry>& InSkeletalMeshIdRegistry,
									 int32 InStateIndex,
                                     uint32 InLodMask)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(BeginUpdate_GameThread);

    	FLiveInstance* LiveInstance = m_pD->FindLiveInstance(InInstanceID);
    	if (!LiveInstance)
    	{
    		UE_LOG(LogMutableCore, Error, TEXT("Invalid instance id in mutable update."));
    		return nullptr;
    	}
    	
		if (!InParams)
		{
			UE_LOG(LogMutableCore, Error, TEXT("Invalid parameters in mutable update."));
			return nullptr;
		}

    	m_pD->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
    	m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;

		m_pD->WorkingMemoryManager.CurrentMeshIdRegistry = InMeshIdRegistry;
    	m_pD->WorkingMemoryManager.CurrentImageIdRegistry = InImageIdRegistry;
    	m_pD->WorkingMemoryManager.CurrentMaterialIdRegistry = InMaterialIdRegistry;
    	m_pD->WorkingMemoryManager.CurrentSkeletalMeshIdRegistry = InSkeletalMeshIdRegistry;
    	
    	
		OP::ADDRESS RootAt = LiveInstance->Model->GetPrivate()->Program.States[InStateIndex].Root;

    	CodeRunnerBegin Runner(*this, LiveInstance->Model, InParams, InLodMask);
    	
    	TManagedPtr<const FInstance> Result = Runner.RunCode(FScheduledOpInline(RootAt, 0));
    	if (!Result)
		{
			// In case of failure return an empty instance, to prevent following code to have to check it every time
			Result = MakeManaged<FInstance>();
		}

    	m_pD->WorkingMemoryManager.CurrentInstanceCache = nullptr;
    	m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;

    	m_pD->WorkingMemoryManager.CurrentMeshIdRegistry = nullptr;
    	m_pD->WorkingMemoryManager.CurrentImageIdRegistry = nullptr;
    	m_pD->WorkingMemoryManager.CurrentMaterialIdRegistry = nullptr;
    	m_pD->WorkingMemoryManager.CurrentSkeletalMeshIdRegistry = nullptr;

		return Result;
	}

	
    TManagedPtr<const FInstance> FSystem::BeginUpdate_MutableThread(FInstance::FID InInstanceID,
		const TSharedPtr<const FParameters>& InParams,
		const TSharedPtr<FMeshIdRegistry>& InMeshIdRegistry,
		const TSharedPtr<FImageIdRegistry>& InImageIdRegistry,
		const TSharedPtr<FMaterialIdRegistry>& InMaterialIdRegistry,
		const TSharedPtr<FSkeletalMeshIdRegistry>& InSkeletalMeshIdRegistry,
		int32 InStateIndex,
		uint32 InLodMask)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(BeginUpdate_MutableThread);
		TRACE_COUNTER_INCREMENT(MutableRuntime_Updates);

		if (!InParams)
		{
			UE_LOG(LogMutableCore, Error, TEXT("Invalid parameters in mutable update."));
			return nullptr;
		}

		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(InInstanceID);
		if (!LiveInstance)
		{
			UE_LOG(LogMutableCore, Error, TEXT("Invalid instance id in mutable update."));
			return nullptr;
		}

		m_pD->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
    	m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;

    	m_pD->WorkingMemoryManager.CurrentMeshIdRegistry = InMeshIdRegistry;
    	m_pD->WorkingMemoryManager.CurrentImageIdRegistry = InImageIdRegistry;
    	m_pD->WorkingMemoryManager.CurrentMaterialIdRegistry = InMaterialIdRegistry;
    	m_pD->WorkingMemoryManager.CurrentSkeletalMeshIdRegistry = InSkeletalMeshIdRegistry;

		FProgram& Program = LiveInstance->Model->GetPrivate()->Program;

		bool bValidState = InStateIndex >= 0 && InStateIndex < (int)Program.States.Num();
		if (!bValidState)
		{
			UE_LOG(LogMutableCore, Error, TEXT("Invalid state in mutable update."));
			return nullptr;
		}

		// This may free resources that allow us to use less memory.
		LiveInstance->Instance = nullptr;

		bool bFullBuild = (InStateIndex != LiveInstance->State);

		LiveInstance->State = InStateIndex;

		// If we changed parameters that are not in this state, we need to rebuild all.
		if (!bFullBuild)
		{
			bFullBuild = m_pD->CheckUpdatedParameters(LiveInstance, InParams, LiveInstance->UpdatedParameters);
		}

		// Remove cached data
		m_pD->WorkingMemoryManager.ClearCacheLayer0();
		if (bFullBuild)
		{
			m_pD->WorkingMemoryManager.ClearCacheLayer1();
		}

		m_pD->WorkingMemoryManager.BeginRunnerThread();

		OP::ADDRESS RootAt = LiveInstance->Model->GetPrivate()->Program.States[InStateIndex].Root;

		// Prepare instance cache
		m_pD->PrepareCache(LiveInstance->Model.Get(), InStateIndex);
		LiveInstance->OldParameters = InParams->Clone();

		// Ensure the model cache has been created
		m_pD->WorkingMemoryManager.FindOrAddModelCache(LiveInstance->Model);

		m_pD->RunCode(LiveInstance->ExternalResourceProvider, LiveInstance->Model, InParams.Get(), RootAt, InLodMask);

		TManagedPtr<const FInstance> Result = LiveInstance->Cache->GetInstance(FCacheAddress(RootAt, 0, 0));

		// Debug check to see if we managed the op-hit-counts correctly
		LiveInstance->Cache->CheckHitCountsCleared();

		LiveInstance->Instance = Result;

    	if (!Result)
		{
			// In case of failure return an empty instance, to prevent following code to have to check it every time
			Result = MakeManaged<FInstance>();
		}

		m_pD->WorkingMemoryManager.EndRunnerThread();

		m_pD->WorkingMemoryManager.CurrentInstanceCache = nullptr;
    	m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;

    	m_pD->WorkingMemoryManager.CurrentMeshIdRegistry = nullptr;
    	m_pD->WorkingMemoryManager.CurrentImageIdRegistry = nullptr;
    	m_pD->WorkingMemoryManager.CurrentMaterialIdRegistry = nullptr;
    	m_pD->WorkingMemoryManager.CurrentSkeletalMeshIdRegistry = nullptr;

		return Result;
	}


    TManagedRef<FImage> BlackImage()
    {
    	return MakeManaged<UE::Mutable::Private::FImage>(16, 16, 1, EImageFormat::RGBA_UByte, EInitializationType::Black);
    }
	

	TManagedPtr<const FImage> FSystem::GetImageInline(FInstance::FID instanceID, const FImageId& ImageId, int32 MipsToSkip)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetImage);

    	if (!ImageId)
    	{
			return BlackImage();
    	}
    	
		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(instanceID);
		check(LiveInstance);
		m_pD->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
		m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;

		OP::ADDRESS RootAddress = ImageId.GetKey()->Address;
		TManagedPtr<const FImage> Result = m_pD->BuildImage(LiveInstance->ExternalResourceProvider, LiveInstance->Model, LiveInstance->OldParameters.Get(), RootAddress, MipsToSkip);

		if (!Result)
		{
			Result = BlackImage();
		}

		m_pD->WorkingMemoryManager.CurrentInstanceCache = nullptr;
    	m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
    	
		return Result;
	}

	UE::Tasks::TTask<TManagedPtr<const FImage>> FSystem::GetImage(UE::Tasks::FTask Prerequisite, FInstance::FID instanceID, const FImageId& ImageId, int32 MipsToSkip)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetImage);

    	if (!ImageId)
    	{
    		return UE::Tasks::Launch(TEXT("FSystem::GetImageInvalid"),
			[]() -> TManagedPtr<const FImage>
			{
				return MakeManaged<FImage>();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
    	}

    	OP::ADDRESS RootAddress = ImageId.GetKey()->Address;

		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(instanceID);
		check(LiveInstance);

    	EOpType OpType = LiveInstance->Model->GetPrivate()->Program.GetOpType(RootAddress);
    	if (GetOpDataType(OpType) != EDataType::Image)
    	{
    		return UE::Tasks::Launch(TEXT("FSystem::GetImageInvalid"),
			[]() -> TManagedPtr<const FImage>
			{
				return MakeManaged<FImage>();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
    	}

    	struct FContext
    	{
    		TSharedPtr<CodeRunner> Runner;
    	};
    	TSharedRef<FContext> Context = MakeShared<FContext>();

    	UE::Tasks::FTask RunnerTask = UE::Tasks::Launch(TEXT("FSystem::GetImage"),
		[Context, SystemPrivate = m_pD, RootAddress, LiveInstance, MipsToSkip]()
		{
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;
			SystemPrivate->WorkingMemoryManager.BeginRunnerThread();

			Context->Runner = CodeRunner::Create(
				SystemPrivate->Settings,
				SystemPrivate,
				EExecutionStrategy::MinimizeMemory,
				LiveInstance->Model,
				LiveInstance->OldParameters.Get(),
				RootAddress, FSystem::AllLODs,
				MipsToSkip,
				false,
				FScheduledOp::EType::Full,
				LiveInstance->ExternalResourceProvider);
				
			constexpr bool bForceInlineExecution = false;
			Context->Runner->StartRun(bForceInlineExecution);
		},
		UE::Tasks::Prerequisites(Prerequisite),
		UE::Tasks::ETaskPriority::Inherit);
    	
		return UE::Tasks::Launch(TEXT("FSystem::GetImageResultTask"),
		[Context, SystemPrivate = m_pD, RootAddress, MipsToSkip]() -> TManagedPtr<const FImage>
		{
			TManagedPtr<const FImage> Result;

			SystemPrivate->bUnrecoverableError = Context->Runner->bUnrecoverableError;
			if (!Context->Runner->bUnrecoverableError)
			{
				Result = SystemPrivate->WorkingMemoryManager.LoadImage(FCacheAddress(RootAddress, 0, MipsToSkip));
			}

			if (!Result)
			{
				Result = MakeManaged<FImage>(16, 16, 1, EImageFormat::RGBA_UByte, EInitializationType::Black);
			}

			SystemPrivate->WorkingMemoryManager.EndRunnerThread();
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = nullptr;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
			
			return Result;
		},
		UE::Tasks::Prerequisites(RunnerTask),
		UE::Tasks::ETaskPriority::Inherit,
		UE::Tasks::EExtendedTaskPriority::Inline);
	}


	// Temporarily make the Image DescCache clear at every image because otherwise it makes some textures 
	// not evaluate their layout and be of size 0 and 0 lods, making them incorrectly evaluate MipsToSkip
	static TAutoConsoleVariable<int32> CVarClearImageDescCache(
		TEXT("mutable.ClearImageDescCache"),
		1,
		TEXT("If different than 0, clear the image desc cache at every image."),
		ECVF_Scalability);

	FExtendedImageDesc FSystem::GetImageDescInline(FInstance::FID instanceID, const FImageId& ImageId)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetImageDesc);

		if (!ImageId)
		{
			return {};
		}
		
		FExtendedImageDesc Result;

		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(instanceID);
		check(LiveInstance);
		m_pD->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
		m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;

		OP::ADDRESS RootAddress = ImageId.GetKey()->Address;

		const UE::Mutable::Private::FModel* Model = LiveInstance->Model.Get();
		const UE::Mutable::Private::FProgram& Program = Model->GetPrivate()->Program;

		// TODO: It should be possible to reuse this data if cleared in the correct places only, together with HeapImageDesc.
		int32 VarValue = CVarClearImageDescCache.GetValueOnAnyThread();
		if (VarValue != 0)
		{
			m_pD->WorkingMemoryManager.CurrentInstanceCache->ClearDescCache();
		}

		UE::Mutable::Private::EOpType OpType = Program.GetOpType(RootAddress);
		if (GetOpDataType(OpType) == EDataType::Image)
		{
			// GetImageDesc may call normal execution paths where meshes are computed.
			m_pD->WorkingMemoryManager.BeginRunnerThread();
					
			int8 executionOptions = 0;
			TSharedRef<CodeRunner> Runner = CodeRunner::Create(
					m_pD->Settings,
					m_pD,
					EExecutionStrategy::MinimizeMemory,
					LiveInstance->Model,
					LiveInstance->OldParameters.Get(),
					RootAddress,
					FSystem::AllLODs,
					executionOptions,
					false,
					FScheduledOp::EType::ImageDesc,
					LiveInstance->ExternalResourceProvider);
			
			constexpr bool bForceInlineExecution = true;
			Runner->StartRun(bForceInlineExecution);

			Result = Runner->GetImageDescResult(RootAddress);

			m_pD->WorkingMemoryManager.EndRunnerThread();
		}

		m_pD->WorkingMemoryManager.CurrentInstanceCache = nullptr;
		m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;

		return Result;
	}


	UE::Tasks::TTask<FExtendedImageDesc> FSystem::GetImageDesc(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FImageId& ImageId)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetImageDesc);

		if (!ImageId)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetImageDescInvalid"),
			[]()
			{
				return FExtendedImageDesc();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
		}
		
		OP::ADDRESS RootAddress = ImageId.GetKey()->Address;
		
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(InstanceID);
		check(LiveInstance);

		EOpType OpType = LiveInstance->Model->GetPrivate()->Program.GetOpType(RootAddress);
		if (GetOpDataType(OpType) != EDataType::Image)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetImageDescInvalid"),
			[]()
			{
				return FExtendedImageDesc();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
		}

		struct FContext
		{
			TSharedPtr<CodeRunner> Runner;
		};
		TSharedRef<FContext> Context = MakeShared<FContext>();
		
		UE::Tasks::FTask RunnerTask = UE::Tasks::Launch(TEXT("FSystem::GetImageDesc"),
		[Context, SystemPrivate = m_pD, LiveInstance, RootAddress]()
		{
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;
				
			// TODO: It should be possible to reuse this data if cleared in the correct places only, together with HeapImageDesc.
			int32 VarValue = CVarClearImageDescCache.GetValueOnAnyThread();
			if (VarValue != 0)
			{
				SystemPrivate->WorkingMemoryManager.CurrentInstanceCache->ClearDescCache();
			}

			SystemPrivate->WorkingMemoryManager.BeginRunnerThread();

			// GetImageDesc may call normal execution paths where meshes are computed.
			int8 ExecutionOptions = 0;
			Context->Runner = CodeRunner::Create(
				SystemPrivate->Settings,
				SystemPrivate,
				EExecutionStrategy::MinimizeMemory,
				LiveInstance->Model,
				LiveInstance->OldParameters.Get(),
				RootAddress,
				FSystem::AllLODs,
				ExecutionOptions,
				false,
				FScheduledOp::EType::ImageDesc,
				LiveInstance->ExternalResourceProvider);

			constexpr bool bForceInlineExecution = false;
			Context->Runner->StartRun(bForceInlineExecution);
		}, 
		UE::Tasks::Prerequisites(Prerequisite),
		UE::Tasks::ETaskPriority::Inherit);
		
		return UE::Tasks::Launch(TEXT("FSystem::GetImageDescResultTask"),
		[Context, SystemPrivate = m_pD, RootAddress]() -> FExtendedImageDesc
		{
			FExtendedImageDesc Result = Context->Runner->GetImageDescResult(RootAddress);

			SystemPrivate->WorkingMemoryManager.EndRunnerThread();
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = nullptr;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;

			return Result;
		},
		UE::Tasks::Prerequisites(RunnerTask),
		UE::Tasks::ETaskPriority::Inherit,
		UE::Tasks::EExtendedTaskPriority::Inline);

	}	

	
    TManagedPtr<const FMesh> FSystem::GetMeshInline(FInstance::FID instanceID, const FMeshId& MeshId, EMeshContentFlags MeshContentFilter)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetMesh);

		if (!MeshId)
		{
			return MakeManaged<FMesh>();
		}

		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(instanceID);
		check(LiveInstance);
		m_pD->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
		m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;

		OP::ADDRESS RootAddress = MeshId.GetKey()->Address;
		TManagedPtr<const FMesh> Result = m_pD->BuildMesh(
			LiveInstance->ExternalResourceProvider,
			LiveInstance->Model,
			LiveInstance->OldParameters.Get(),
			RootAddress,
			MeshContentFilter);

		// If the mesh is null it means empty, but we still need to return a valid one
		if (!Result)
		{
			Result = MakeManaged<FMesh>();
		}

		m_pD->WorkingMemoryManager.CurrentInstanceCache = nullptr;
		m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
		
		return Result;
	}
	

    UE::Tasks::TTask<TManagedPtr<const FMesh>> FSystem::GetMesh(UE::Tasks::FTask Prerequisite, FInstance::FID instanceID, const FMeshId& MeshId, EMeshContentFlags MeshContentFilter)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetMesh);
		
		if (!MeshId)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetMeshInvalid"),
			[]() -> TManagedPtr<const FMesh>
			{
				return MakeManaged<FMesh>();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
		}

		OP::ADDRESS RootAddress = MeshId.GetKey()->Address;

		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(instanceID);
		check(LiveInstance);
		
		EOpType OpType = LiveInstance->Model->GetPrivate()->Program.GetOpType(RootAddress);
		if (GetOpDataType(OpType) != EDataType::Mesh)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetMeshInvalid"),
			[]() -> TManagedPtr<const FMesh>
			{
				return MakeManaged<FMesh>();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
		}

		struct FContext
		{
			TSharedPtr<CodeRunner> Runner;
		};
		TSharedRef<FContext> Context = MakeShared<FContext>();
		
		UE::Tasks::FTask RunnerTask = UE::Tasks::Launch(TEXT("FSystem::GetMesh"),
		[Context, SystemPrivate = m_pD, RootAddress, LiveInstance, MeshContentFilter]()
		{
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;
			SystemPrivate->WorkingMemoryManager.BeginRunnerThread();
			
			uint8 ExecutionOptions = static_cast<uint8>(MeshContentFilter);
			Context->Runner = CodeRunner::Create(
					SystemPrivate->Settings,
					SystemPrivate, 
					EExecutionStrategy::MinimizeMemory, 
					LiveInstance->Model, 
					LiveInstance->OldParameters.Get(), 
					RootAddress, 
					FSystem::AllLODs, 
					ExecutionOptions, 
					false, 
					FScheduledOp::EType::Full,
					LiveInstance->ExternalResourceProvider);
	
			constexpr bool bForceInlineExecution = false;
			Context->Runner->StartRun(bForceInlineExecution);
		},
		UE::Tasks::Prerequisites(Prerequisite),
		UE::Tasks::ETaskPriority::Inherit);
		
		return UE::Tasks::Launch(TEXT("FSystem::GetMeshResultTask"),
		[Context, SystemPrivate = m_pD, RootAddress, MeshContentFilter]() -> TManagedPtr<const FMesh>
		{
			TManagedPtr<const FMesh> Result;

			SystemPrivate->bUnrecoverableError = Context->Runner->bUnrecoverableError;
			if (!Context->Runner->bUnrecoverableError)
			{
				Result = SystemPrivate->WorkingMemoryManager.LoadMesh(FCacheAddress(RootAddress, 0, static_cast<uint8>(MeshContentFilter)));
			}
			
			SystemPrivate->WorkingMemoryManager.EndRunnerThread();
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = nullptr;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
			
			return Result;
		},
		UE::Tasks::Prerequisites(RunnerTask),
		UE::Tasks::ETaskPriority::Inherit,
		UE::Tasks::EExtendedTaskPriority::Inline);
	}


	UE::Tasks::TTask<TManagedPtr<const FSkeletalMesh>> FSystem::GetSkeletalMesh(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FSkeletalMeshId& SkeletalMeshId, EMeshContentFlags SkeletalMeshContentFilter)
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetSkeletalMesh);
		
		if (!SkeletalMeshId)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetSkeletalMeshInvalid"),
			[]() -> TManagedPtr<const FSkeletalMesh>
			{
				return MakeManaged<FSkeletalMesh>();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
		}

		OP::ADDRESS RootAddress = SkeletalMeshId.GetKey()->Address;
		
		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(InstanceID);
		check(LiveInstance);
		
		UE::Mutable::Private::EOpType OpType = LiveInstance->Model->GetPrivate()->Program.GetOpType(RootAddress);
		if (GetOpDataType(OpType) != EDataType::SkeletalMesh)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetSkeletalMeshInvalid"),
				[]() -> TManagedPtr<const FSkeletalMesh>
				{
					return MakeManaged<FSkeletalMesh>();
				},
				UE::Tasks::Prerequisites(Prerequisite),
				UE::Tasks::ETaskPriority::Inherit,
				UE::Tasks::EExtendedTaskPriority::Inline);
		}

		struct FContext
		{
			TSharedPtr<CodeRunner> Runner;
		};
		TSharedRef<FContext> Context = MakeShared<FContext>();
		
		UE::Tasks::FTask RunnerTask = UE::Tasks::Launch(TEXT("FSystem::GetSkeletalMesh"),
		[Context, SystemPrivate = m_pD, RootAddress, LiveInstance, SkeletalMeshContentFilter]()
		{
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;
			SystemPrivate->WorkingMemoryManager.BeginRunnerThread();

			Context->Runner = CodeRunner::Create(
					SystemPrivate->Settings,
					SystemPrivate, 
					EExecutionStrategy::MinimizeMemory, 
					LiveInstance->Model, 
					LiveInstance->OldParameters.Get(), 
					RootAddress, 
					FSystem::AllLODs, 
					static_cast<uint8>(SkeletalMeshContentFilter), 
					false, 
					FScheduledOp::EType::Full,
					LiveInstance->ExternalResourceProvider);

			constexpr bool bForceInlineExecution = false;
			Context->Runner->StartRun(bForceInlineExecution);
		},
		UE::Tasks::Prerequisites(Prerequisite),
		UE::Tasks::ETaskPriority::Inherit);
		
		return UE::Tasks::Launch(TEXT("FSystem::GetSkeletalMeshResultTask"),
		[Context, SystemPrivate = m_pD, RootAddress, SkeletalMeshContentFilter]() -> TManagedPtr<const FSkeletalMesh>
		{
			TManagedPtr<const FSkeletalMesh> Result;

			SystemPrivate->bUnrecoverableError = Context->Runner->bUnrecoverableError;
			if (!Context->Runner->bUnrecoverableError)
			{
				Result = SystemPrivate->WorkingMemoryManager.LoadSkeletalMesh(FCacheAddress(RootAddress, 0, static_cast<uint8>(SkeletalMeshContentFilter)));
			}
			
			SystemPrivate->WorkingMemoryManager.EndRunnerThread();
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = nullptr;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
			
			return Result;
		},
		UE::Tasks::Prerequisites(RunnerTask),
		UE::Tasks::ETaskPriority::Inherit,
		UE::Tasks::EExtendedTaskPriority::Inline);
	}

	
	UE::Tasks::TTask<TManagedPtr<const FMaterial>> FSystem::GetMaterial(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FMaterialId& MaterialId)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(SystemGetMaterial);
		
		if (!MaterialId)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetMaterialInvalid"),
			[]() -> TManagedPtr<const FMaterial>
			{
				return MakeManaged<FMaterial>();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
		}
		
		OP::ADDRESS RootAddress = MaterialId.GetKey()->Address;
	
		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(InstanceID);
		check(LiveInstance);
		
		EOpType OpType = LiveInstance->Model->GetPrivate()->Program.GetOpType(RootAddress);
		if (GetOpDataType(OpType) != EDataType::Material)
		{
			return UE::Tasks::Launch(TEXT("FSystem::GetMaterialInvalid"),
			[]() -> TManagedPtr<const FMaterial>
			{
				return MakeManaged<FMaterial>();
			},
			UE::Tasks::Prerequisites(Prerequisite),
			UE::Tasks::ETaskPriority::Inherit,
			UE::Tasks::EExtendedTaskPriority::Inline);
		}

		struct FContext
		{
			TSharedPtr<CodeRunner> Runner;
		};
		TSharedRef<FContext> Context = MakeShared<FContext>();
		
		UE::Tasks::FTask RunnerTask = UE::Tasks::Launch(TEXT("FSystem::GetMaterial"),
		[Context, SystemPrivate = m_pD, RootAddress, LiveInstance]()
		{
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;
			SystemPrivate->WorkingMemoryManager.BeginRunnerThread();
				
			Context->Runner = CodeRunner::Create(
					SystemPrivate->Settings,
					SystemPrivate, 
					EExecutionStrategy::MinimizeMemory, 
					LiveInstance->Model, 
					LiveInstance->OldParameters.Get(), 
					RootAddress, 
					FSystem::AllLODs, 
					0,
					true, 
					FScheduledOp::EType::Full,
					LiveInstance->ExternalResourceProvider);

			constexpr bool bForceInlineExecution = false;
			Context->Runner->StartRun(bForceInlineExecution);
		},
		UE::Tasks::Prerequisites(Prerequisite),
		UE::Tasks::ETaskPriority::Inherit);
		
		return UE::Tasks::Launch(TEXT("FSystem::GetMaterialResultTask"),
		[Context, SystemPrivate = m_pD, RootAddress]() -> TManagedPtr<const FMaterial>
		{
			TManagedPtr<const FMaterial> Result;

			SystemPrivate->bUnrecoverableError = Context->Runner->bUnrecoverableError;
			if (!Context->Runner->bUnrecoverableError)
			{
				Result = SystemPrivate->WorkingMemoryManager.LoadMaterial(FCacheAddress(RootAddress, 0, 0));
			}
			
			SystemPrivate->WorkingMemoryManager.EndRunnerThread();
			SystemPrivate->WorkingMemoryManager.CurrentInstanceCache = nullptr;
			SystemPrivate->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
			
			return Result;
		},
		UE::Tasks::Prerequisites(RunnerTask),
		UE::Tasks::ETaskPriority::Inherit,
		UE::Tasks::EExtendedTaskPriority::Inline);
	}
	

	void FSystem::EndUpdate(FInstance::FID instanceID)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(EndUpdate);

		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(instanceID);
		if (LiveInstance)
		{
			LiveInstance->Instance = nullptr;

			// Debug check to see if we managed the op-hit-counts correctly
			LiveInstance->Cache->CheckHitCountsCleared();

			m_pD->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
			m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;

			// We don't want to clear the cache layer 1 because it contains data that can be useful for a 
			// future update (same states, just runtime parameters changed).
			//m_pD->WorkingMemoryManager.ClearCacheLayer1();

			// We need to clear the layer 0 cache, because it contains data that is only valid for the current 
			// parameter values (unless it is data marked as state cache)
			m_pD->WorkingMemoryManager.ClearCacheLayer0();

			m_pD->WorkingMemoryManager.CurrentInstanceCache = nullptr;
			m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
		}

		// Reduce the cache until it fits the limit.
		m_pD->WorkingMemoryManager.EnsureBudgetBelow(0);

		// If we don't constrain the memory budget, free the pooled images or they may pile up.
		if (m_pD->WorkingMemoryManager.BudgetBytes == 0)
		{
			m_pD->WorkingMemoryManager.PooledImages.Empty();
		}

		m_pD->UpdateStats();
	}


    //---------------------------------------------------------------------------------------------
    void FSystem::ReleaseInstance( FInstance::FID instanceID )
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		MUTABLE_CPUPROFILER_SCOPE(ReleaseInstance);

		for (int32 Index = 0; Index < m_pD->WorkingMemoryManager.LiveInstances.Num(); ++Index)
		{
			FLiveInstance& Instance = m_pD->WorkingMemoryManager.LiveInstances[Index];
			if (Instance.InstanceID == instanceID)
			{
				m_pD->WorkingMemoryManager.LiveInstances.RemoveAtSwap(Index);
				break;
			}
		}

 		int32 Removed = m_pD->WorkingMemoryManager.LiveInstances.RemoveAllSwap(
			[instanceID](const FLiveInstance& Instance)
			{
				return (Instance.InstanceID == instanceID);
			});

		TRACE_COUNTER_SET(MutableRuntime_LiveInstances, m_pD->WorkingMemoryManager.LiveInstances.Num());

	}


    //---------------------------------------------------------------------------------------------
    class RelevantParameterVisitor : public UniqueDiscreteCoveredCodeVisitor<>
    {
    public:

        RelevantParameterVisitor
            (
                FSystem::Private* InSystem,
				const TSharedPtr<const FModel>& InModel,
                const TSharedPtr<const FParameters>& InParams,
                bool* InFlags
            )
            : UniqueDiscreteCoveredCodeVisitor<>( InSystem, InModel, InParams, FSystem::AllLODs )
        {
            Flags = InFlags;

            FMemory::Memset( Flags, 0, sizeof(bool)*InParams->GetCount() );

            OP::ADDRESS at = InModel->GetPrivate()->Program.States[0].Root;

            Run( at );
        }


        bool Visit( OP::ADDRESS at, FProgram& Program ) override
        {
            switch ( Program.GetOpType(at) )
            {
            case EOpType::BO_PARAMETER:
            case EOpType::NU_PARAMETER:
            case EOpType::SC_PARAMETER:
            case EOpType::CO_PARAMETER:
            case EOpType::PR_PARAMETER:
			case EOpType::IM_PARAMETER:
			case EOpType::SK_PARAMETER:
			case EOpType::MA_PARAMETER:
			case EOpType::MI_PARAMETER:
			case EOpType::IS_PARAMETER:
            {
				OP::ParameterArgs args = Program.GetOpArgs<OP::ParameterArgs>(at);
				OP::ADDRESS ParamIndex = args.variable;
                Flags[ParamIndex] = true;
                break;
            }
            default:
                break;
            }

            return UniqueDiscreteCoveredCodeVisitor<>::Visit( at, Program );
        }

    private:

        //! Non-owned result buffer
        bool* Flags;
    };


    //---------------------------------------------------------------------------------------------
    void FSystem::GetParameterRelevancy( FInstance::FID InstanceID,
                                        const TSharedPtr<const FParameters>& FParameters,
                                        bool* Flags )
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		// Find the live instance
		FLiveInstance* LiveInstance = m_pD->FindLiveInstance(InstanceID);
		check(LiveInstance);
		m_pD->WorkingMemoryManager.CurrentInstanceCache = LiveInstance->Cache;
		m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = LiveInstance->PassthroughObjectLoader;
		
		RelevantParameterVisitor visitor( m_pD, LiveInstance->Model, FParameters, Flags );

		m_pD->WorkingMemoryManager.CurrentInstanceCache = nullptr;
		m_pD->WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
    }


    //---------------------------------------------------------------------------------------------
	inline FLiveInstance* FSystem::Private::FindLiveInstance(FInstance::FID id)
	{
		for (int32 i = 0; i < WorkingMemoryManager.LiveInstances.Num(); ++i)
		{
			if (WorkingMemoryManager.LiveInstances[i].InstanceID == id)
			{
				return &WorkingMemoryManager.LiveInstances[i];
			}
		}
		return nullptr;
	}


	//---------------------------------------------------------------------------------------------
	bool FSystem::Private::CheckUpdatedParameters( const FLiveInstance* LiveInstance,
                                 const TSharedPtr<const FParameters>& Params,
                                 uint64& UpdatedParameters)
    {
        bool bFullBuild = false;

		if (!LiveInstance->OldParameters)
		{
			UpdatedParameters = AllParametersMask;
			return true;
		}

        // check what parameters have changed
		UpdatedParameters = 0;
        const FProgram& Program = LiveInstance->Model->GetPrivate()->Program;
        const TArray<int>& runtimeParams = Program.States[ LiveInstance->State ].m_runtimeParameters;

        check( Params->GetCount() == (int)Program.Parameters.Num() );
        check( !LiveInstance->OldParameters
			||
			Params->GetCount() == LiveInstance->OldParameters->GetCount() );

        for ( int32 p=0; p<Program.Parameters.Num() && !bFullBuild; ++p )
        {
            bool isRuntime = runtimeParams.Contains( p );
            bool changed = !Params->HasSameValue( p, LiveInstance->OldParameters, p );

            if (changed && isRuntime)
            {
				uint64 runtimeIndex = runtimeParams.IndexOfByKey(p);
				UpdatedParameters |= uint64(1) << runtimeIndex;
            }
            else if (changed)
            {
                // A non-runtime parameter has changed, we need a full build.
                // TODO: report, or log somehow.
				bFullBuild = true;
                UpdatedParameters = AllParametersMask;
            }
        }

        return bFullBuild;
    }


	//---------------------------------------------------------------------------------------------
	void FSystem::Private::BeginBuild(const TSharedPtr<const FModel>& InModel,
		const TSharedPtr<FMeshIdRegistry>& InMeshIdRegistry,
		const TSharedPtr<FImageIdRegistry>& InImageIdRegistry,
		const TSharedPtr<FMaterialIdRegistry>& InMaterialIdRegistry,
		const TSharedPtr<FSkeletalMeshIdRegistry>& InSkeletalMeshIdRegistry)
	{
		// We don't have a FLiveInstance, let's create the memory
		// \TODO: There is no clear moment to remove this... EndBuild?
		WorkingMemoryManager.CurrentInstanceCache = MakeShared<FProgramCache>();
		WorkingMemoryManager.CurrentInstanceCache->Init(InModel->GetPrivate()->Program.OpAddress.Num());

    	WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
    	
    	WorkingMemoryManager.CurrentMeshIdRegistry = InMeshIdRegistry;
    	WorkingMemoryManager.CurrentImageIdRegistry = InImageIdRegistry;
    	WorkingMemoryManager.CurrentMaterialIdRegistry = InMaterialIdRegistry;
    	WorkingMemoryManager.CurrentSkeletalMeshIdRegistry = InSkeletalMeshIdRegistry;
    	
		// Ensure the model cache has been created
		WorkingMemoryManager.FindOrAddModelCache(InModel);

		PrepareCache(InModel.Get(), -1);
	}


	//---------------------------------------------------------------------------------------------
	void FSystem::Private::EndBuild()
	{
		WorkingMemoryManager.CurrentInstanceCache = nullptr;
		WorkingMemoryManager.CurrentPassthroughObjectLoader = nullptr;
    	WorkingMemoryManager.CurrentMeshIdRegistry = nullptr;
    	WorkingMemoryManager.CurrentImageIdRegistry = nullptr;
    	WorkingMemoryManager.CurrentMaterialIdRegistry = nullptr;
    	WorkingMemoryManager.CurrentSkeletalMeshIdRegistry = nullptr;
	}


	//---------------------------------------------------------------------------------------------
	void FSystem::Private::RunCode(
		const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider,
		const TSharedPtr<const FModel>& InModel,
		const FParameters* InParameters,
		OP::ADDRESS InCodeRoot,
		uint32 InLODs,
		uint8 ExecutionOptions)
	{
		TSharedRef<CodeRunner> Runner = CodeRunner::Create(
			Settings,
			this,
			EExecutionStrategy::MinimizeMemory,
			InModel,
			InParameters,
			InCodeRoot,
			InLODs,
			ExecutionOptions,
			false,
			FScheduledOp::EType::Full,
			ExternalResourceProvider);
		
		constexpr bool bForceInlineExecutution = true;
		Runner->StartRun(bForceInlineExecutution);
		
		bUnrecoverableError = Runner->bUnrecoverableError;
	}


	//---------------------------------------------------------------------------------------------
	bool FSystem::Private::BuildBool(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

		RunCode(ExternalResourceProvider, pModel, Params, at);

		bool bResult = false;
		if (!bUnrecoverableError)
		{
			bResult = WorkingMemoryManager.CurrentInstanceCache->GetBool(FCacheAddress(at, 0, 0));
		}

		WorkingMemoryManager.EndRunnerThread();

		return bResult;
	}


	//---------------------------------------------------------------------------------------------
	float FSystem::Private::BuildScalar(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

		RunCode(ExternalResourceProvider, pModel, Params, at);

		float Result = 0.0f;		
		if (!bUnrecoverableError)
		{
			Result = WorkingMemoryManager.CurrentInstanceCache->GetScalar(FCacheAddress(at, 0, 0));
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}


	//---------------------------------------------------------------------------------------------
	int32 FSystem::Private::BuildInt(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

		RunCode(ExternalResourceProvider, pModel, Params, at);

		int32 Result = 0;
		if (!bUnrecoverableError)
		{
			Result = WorkingMemoryManager.CurrentInstanceCache->GetInt(FCacheAddress(at, 0, 0));
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}


	//---------------------------------------------------------------------------------------------
	FVector4f FSystem::Private::BuildColour(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

		FVector4f Result(0,0,0,1);

		UE::Mutable::Private::EOpType OpType = pModel->GetPrivate()->Program.GetOpType(at);
		if (GetOpDataType(OpType) == EDataType::Color)
		{
			RunCode(ExternalResourceProvider, pModel, Params, at);
			if (!bUnrecoverableError)
			{
				Result = WorkingMemoryManager.CurrentInstanceCache->GetColour(FCacheAddress(at, 0, 0));
			}
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}

	
	//---------------------------------------------------------------------------------------------
	FProjector FSystem::Private::BuildProjector(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

    	RunCode(ExternalResourceProvider, pModel, Params, at);

		FProjector Result;
		if (!bUnrecoverableError)
		{
			Result = WorkingMemoryManager.CurrentInstanceCache->GetProjector(FCacheAddress(at, 0, 0));
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}

	
	TManagedPtr<const FImage> FSystem::Private::BuildImage(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at, int32 MipsToSkip)
	{
		WorkingMemoryManager.BeginRunnerThread();

		TManagedPtr<const FImage> Result;

		UE::Mutable::Private::EOpType OpType = pModel->GetPrivate()->Program.GetOpType(at);
		if (GetOpDataType(OpType) == EDataType::Image)
		{
			RunCode(ExternalResourceProvider, pModel, Params, at, FSystem::AllLODs, uint8(MipsToSkip));
			if (!bUnrecoverableError)
			{
				Result = WorkingMemoryManager.LoadImage(FCacheAddress(at, 0, MipsToSkip));
			}			
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}


	TManagedPtr<const FMesh> FSystem::Private::BuildMesh(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAddress, EMeshContentFlags MeshContentFilter)
	{
		WorkingMemoryManager.BeginRunnerThread();

		TManagedPtr<const FMesh> Result;

		UE::Mutable::Private::EOpType OpType = Model->GetPrivate()->Program.GetOpType(RootAddress);

		if (GetOpDataType(OpType) == EDataType::Mesh)
		{
			uint8 ExecutionOptions = static_cast<uint8>(MeshContentFilter);
			RunCode(ExternalResourceProvider, Model, Params, RootAddress, FSystem::AllLODs, ExecutionOptions);
			if (!bUnrecoverableError)
			{
				Result = WorkingMemoryManager.LoadMesh(FCacheAddress(RootAddress, 0, ExecutionOptions));
			}
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}


	TManagedPtr<const FInstance> FSystem::Private::BuildInstance(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

		TManagedPtr<const FInstance> Result;

		UE::Mutable::Private::EOpType OpType = pModel->GetPrivate()->Program.GetOpType(at);
		if (GetOpDataType(OpType) == EDataType::Instance)
		{
			RunCode(ExternalResourceProvider, pModel, Params, at);
			if (!bUnrecoverableError)
			{
				Result = WorkingMemoryManager.CurrentInstanceCache->GetInstance(FCacheAddress(at, 0, 0));
			}
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}


	TManagedPtr<const FLayout> FSystem::Private::BuildLayout(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

		TManagedPtr<const FLayout> Result;

		if (pModel->GetPrivate()->Program.States[0].Root)
		{
			UE::Mutable::Private::EOpType OpType = pModel->GetPrivate()->Program.GetOpType(at);
			if (GetOpDataType(OpType) == EDataType::Layout)
			{
				RunCode(ExternalResourceProvider, pModel, Params, at);
				if (!bUnrecoverableError)
				{
					Result = WorkingMemoryManager.CurrentInstanceCache->GetLayout(FCacheAddress(at, 0, 0));
				}
			}
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}


	//---------------------------------------------------------------------------------------------
	TManagedPtr<const String> FSystem::Private::BuildString(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>& pModel, const FParameters* Params, OP::ADDRESS at)
	{
		WorkingMemoryManager.BeginRunnerThread();

		TManagedPtr<const String> Result;

		if (pModel->GetPrivate()->Program.States[0].Root)
		{
			UE::Mutable::Private::EOpType OpType = pModel->GetPrivate()->Program.GetOpType(at);
			if (GetOpDataType(OpType) == EDataType::String)
			{
				RunCode(ExternalResourceProvider, pModel, Params, at);
				if (!bUnrecoverableError)
				{
					Result = WorkingMemoryManager.CurrentInstanceCache->GetString(FCacheAddress(at, 0, 0));
				}
			}
		}

		WorkingMemoryManager.EndRunnerThread();

		return Result;
	}


	//---------------------------------------------------------------------------------------------
	void FSystem::Private::PrepareCache( const FModel* InModel, int32 InState)
	{
		MUTABLE_CPUPROFILER_SCOPE(PrepareCache);

		FProgram& Program = InModel->GetPrivate()->Program;
		int32 OpCount = Program.OpAddress.Num();
		WorkingMemoryManager.CurrentInstanceCache->Init(OpCount);

		// Clear cache flags of existing data
		CodeContainer<FProgramCache::FOpExecutionData>::iterator It = WorkingMemoryManager.CurrentInstanceCache->OpExecutionData.begin();
		for (; It.IsValid(); ++It)
		{
			(*It).OpHitCount = 0; // This should already be 0, but just in case.
			(*It).IsCacheLocked = false;
		}

		// Mark the resources that have to be cached to update the instance in this state
		if (InState >= 0 && InState< Program.States.Num())
		{
			const FProgram::FState& State = Program.States[InState];
			for (uint32 Address : State.m_updateCache)
			{
				WorkingMemoryManager.CurrentInstanceCache->SetForceCached(Address);
			}
		}
	}


	//---------------------------------------------------------------------------------------------
	void FSystem::Private::UpdateStats()
	{
		// Updater stats
		int32 WorkingMemoryKb = WorkingMemoryManager.BudgetBytes / 1024;
		SET_DWORD_STAT(STAT_MutableWorkingMemory, WorkingMemoryKb);

		int32 WorkingMemoryExcessKb = WorkingMemoryManager.BudgetExcessBytes / 1024;
		SET_DWORD_STAT(STAT_MutableWorkingMemoryExcess, WorkingMemoryExcessKb);

		int32 CurrentMemoryKb = WorkingMemoryManager.GetCurrentMemoryBytes() / 1024;
		SET_DWORD_STAT(STAT_MutableCurrentMemory, CurrentMemoryKb);
	}


	//---------------------------------------------------------------------------------------------
	void FWorkingMemoryManager::LogWorkingMemory(const CodeRunner* CurrentRunner) const
	{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

		MUTABLE_CPUPROFILER_SCOPE(LogWorkingMemory);

		// For now, we calculate these for every log. We will later track on resource creation, destruction or state change.
		// All resource memory is tracked by the memory allocator, but that does not give information about where the memory is
		// located. Keep the localized memory computation for now.   
		const uint32 RomBytes = GetRomBytes();
		const uint32 CacheBytes = GetCacheBytes();
		uint32 HeapBytes = 0;
	
		for (const CodeRunner::FScheduledOpData& Data : CurrentRunner->HeapData)
		{
			if (Data.Resource)
			{
				HeapBytes += Data.Resource->GetDataSize();
			}
		}


		// Get allocator counters.
		const SSIZE_T ImageAllocBytes	 = MemoryCounters::FImageMemoryCounter::Get().load(std::memory_order_relaxed);
		const SSIZE_T MeshAllocBytes     = MemoryCounters::FMeshMemoryCounter::Get().load(std::memory_order_relaxed);
		const SSIZE_T StreamAllocBytes   = MemoryCounters::FStreamingMemoryCounter::Get().load(std::memory_order_relaxed);
		const SSIZE_T InternalAllocBytes = MemoryCounters::FInternalMemoryCounter::Get().load(std::memory_order_relaxed);

		SSIZE_T TotalBytes = ImageAllocBytes + MeshAllocBytes + StreamAllocBytes + InternalAllocBytes;

		UE_LOG(LogMutableCore, Log, 
			TEXT("Mem KB: ImageAlloc %7d, MeshAlloc %7d, StreamAlloc %7d, InternalAlloc %7d, AllocTotal %7d / %7d")
			TEXT("Resources MemLoc: Cache0+1 %7d, Rom %7d, Heap %7d"),
			ImageAllocBytes/1024, MeshAllocBytes/1024, StreamAllocBytes/1024, InternalAllocBytes/1024, TotalBytes/1024, BudgetBytes/1024, CacheBytes/1024, RomBytes/1024, HeapBytes/1024);

		TRACE_COUNTER_SET(MutableRuntime_MemRom,      RomBytes);
		TRACE_COUNTER_SET(MutableRuntime_MemInternal, InternalAllocBytes);
		TRACE_COUNTER_SET(MutableRuntime_MemMesh,     MeshAllocBytes);
		TRACE_COUNTER_SET(MutableRuntime_MemImage,    ImageAllocBytes);
		TRACE_COUNTER_SET(MutableRuntime_MemStream,   StreamAllocBytes);
		TRACE_COUNTER_SET(MutableRuntime_MemTotal,    TotalBytes);
		TRACE_COUNTER_SET(MutableRuntime_MemBudget,   BudgetBytes);
#endif
	}



	//---------------------------------------------------------------------------------------------
	FWorkingMemoryManager::FModelCacheEntry* FWorkingMemoryManager::FindModelCache(const FModel* InModel)
	{
		check(InModel);

		for (FModelCacheEntry& c : CachePerModel)
		{
			TSharedPtr<const FModel> pCandidate = c.Model.Pin();
			if (pCandidate)
			{
				if (pCandidate.Get() == InModel)
				{
					return &c;
				}
			}
		}

		return nullptr;
	}

    //---------------------------------------------------------------------------------------------
	FWorkingMemoryManager::FModelCacheEntry& FWorkingMemoryManager::FindOrAddModelCache(const TSharedPtr<const FModel>& InModel)
    {
        check(InModel);

		// First clean stray data for models that may have been unloaded.
		for (int32 CacheIndex=0; CacheIndex<CachePerModel.Num(); )
		{
			if (!CachePerModel[CacheIndex].Model.Pin())
			{
				CachePerModel.RemoveAtSwap(CacheIndex);
			}
			else
			{
				++CacheIndex;
			}
		}


		FModelCacheEntry* ExistingCache = FindModelCache(InModel.Get());
		if (ExistingCache)
		{
			return *ExistingCache;
		}        

        // Not found. Add new
		FModelCacheEntry n;
        n.Model = TWeakPtr<const FModel>(InModel);
		n.PendingOpsPerRom.SetNum(InModel->GetPrivate()->Program.Roms.Num());
    	n.RomWeights.SetNumZeroed(InModel->GetPrivate()->Program.Roms.Num());
    	CachePerModel.Add(n);
        return CachePerModel.Last();
    }


	int64 FWorkingMemoryManager::GetCurrentMemoryBytes() const
	{
		MUTABLE_CPUPROFILER_SCOPE(GetCurrentMemoryBytes);

		SSIZE_T TotalBytes = MemoryCounters::FImageMemoryCounter::Get().load(std::memory_order_relaxed) + 
						     MemoryCounters::FMeshMemoryCounter::Get().load(std::memory_order_relaxed) +
							 MemoryCounters::FStreamingMemoryCounter::Get().load(std::memory_order_relaxed) +
							 MemoryCounters::FInternalMemoryCounter::Get().load(std::memory_order_relaxed);

		return TotalBytes;
	}

	bool FWorkingMemoryManager::IsMemoryBudgetFull() const
	{
		// If we have 0 budget it means we have unlimited budget
		if (BudgetBytes == 0)
		{
			return false;
		}

		uint64 CurrentBytes = GetCurrentMemoryBytes();
		uint64 BudgetThresholdBytes = (BudgetBytes * 9) / 10;
		
		return CurrentBytes > BudgetThresholdBytes;
	}

	bool FWorkingMemoryManager::EnsureBudgetBelow( uint64 AdditionalMemory )
    {
		MUTABLE_CPUPROFILER_SCOPE(EnsureBudgetBelow);

		// If we have 0 budget it means we have unlimited budget
		if (BudgetBytes == 0)
		{
			return true;
		}		

		int64 TotalBytes = GetCurrentMemoryBytes();

		// Add the extra memory that we are trying to allocate when we return.
		TotalBytes += AdditionalMemory;

        bool bFinished = TotalBytes <= BudgetBytes;
	
		// Try to free loaded roms
		if (!bFinished)
		{
			MUTABLE_CPUPROFILER_SCOPE(EnsureBudgetBelow_FreeRoms);

			struct FRomRef
			{
				const FModel* Model = nullptr;
				int32 RomIndex = 0;
			};

			TArray<TPair<float, FRomRef>> Candidates;
			Candidates.Reserve(512);

			SSIZE_T RomBytes = 0;
			for (FModelCacheEntry& ModelCache : CachePerModel)
			{
				TSharedPtr<const FModel> CacheModel = ModelCache.Model.Pin();
				if (CacheModel)
				{
					UE::Mutable::Private::FProgram& Program = CacheModel->GetPrivate()->Program;
					check(ModelCache.RomWeights.Num() == Program.Roms.Num());
	
					check(Program.LoadedMemTrackedRoms.GetMaxIndex() <= Program.Roms.Num());

					for (TSparseArray<uint8>::TConstIterator Iter = Program.LoadedMemTrackedRoms.CreateConstIterator(); Iter; ++Iter)
					{
						const int32 RomIndex = Iter.GetIndex();

						const FRomDataRuntime& Rom = Program.Roms[RomIndex];
						check(Program.IsRomLoaded(RomIndex));
						check(Rom.ResourceType == (uint32)*Iter);

						RomBytes += CacheModel->GetPrivate()->Program.GetRomBytes(RomIndex);

						// We cannot unload a rom if some operation is expecting it.
						const bool bIsRomLocked = ModelCache.PendingOpsPerRom.IsValidIndex(RomIndex) && 
												  ModelCache.PendingOpsPerRom[RomIndex] > 0;
						if (!bIsRomLocked)
						{
							constexpr float FactorWeight = 100.0f;
							constexpr float FactorTime = -1.0f;
							float Priority = FactorWeight * float(ModelCache.RomWeights[RomIndex].Get<0>()) +
											 FactorTime * float((RomTick - ModelCache.RomWeights[RomIndex].Get<1>()));

							Candidates.Emplace(Priority, FRomRef{ CacheModel.Get(), RomIndex });
						}
					}
				}
			}

			// Don't sort all candidates, make it a heap in O(N) time. We may not need to visit all elements.
			auto CompareCandidates = [](const TPair<float, FRomRef>& A, const TPair<float, FRomRef>& B) { return A.Key < B.Key; };
			Candidates.Heapify(CompareCandidates);

			SSIZE_T CandidatesRomBytes = 0;
			for (const TPair<float, FRomRef>& Entry : Candidates)
			{
				CandidatesRomBytes += Entry.Value.Model->GetPrivate()->Program.GetRomBytes(Entry.Value.RomIndex);
			}
		
			while (!bFinished && Candidates.Num())
			{
				MUTABLE_CPUPROFILER_SCOPE(EnsureBudgetBelow_UnloadRom);

				TPair<float, FRomRef> Candidate = Candidates.HeapTop();

				// UE_LOG(LogMutableCore,Log, "Unloading rom because of memory budget: %d.", lowestPriorityRom);
				int32 UnloadedSize = 0;
				Candidate.Value.Model->GetPrivate()->Program.UnloadRom(Candidate.Value.RomIndex, &UnloadedSize);
				TotalBytes -= UnloadedSize;
				bFinished = TotalBytes <= BudgetBytes;

				if (!bFinished)
				{
					Candidates.HeapPopDiscard(CompareCandidates, EAllowShrinking::No);
				}
			}
		}

		auto TryRemoveFromCache = [&bFinished, &TotalBytes, Budget = BudgetBytes](FProgramCache& Cache)
		{
			int32 ImageRemovedBytes = 0;

			for (const TManagedWeakPtr<const FImage>& ImageResult : Cache.ImageResults)
			{
				TManagedPtr<const FImage> StrongImagePtr = ImageResult.Pin();
				if (!StrongImagePtr)
				{
					continue;
				}

				int32 ImageDataSize = StrongImagePtr->GetDataSize();
				if (StrongImagePtr.TryDeleteObject())
				{
					ImageRemovedBytes += ImageDataSize;
				}

				bFinished = TotalBytes - ImageRemovedBytes <= Budget;

				if (bFinished)
				{
					break;
				}
			}

			TotalBytes -= ImageRemovedBytes;
			if (bFinished)
			{
				return;
			}

			int32 MeshRemovedBytes = 0;
			for (const TManagedWeakPtr<const FMesh>& MeshResult : Cache.MeshResults)
			{
				TManagedPtr<const FMesh> StrongMeshPtr = MeshResult.Pin();
				if (!StrongMeshPtr)
				{
					continue;
				}

				int32 MeshDataSize = StrongMeshPtr->GetDataSize();
				if (StrongMeshPtr.TryDeleteObject())
				{
					MeshRemovedBytes += MeshDataSize;
				}

				bFinished = TotalBytes - MeshRemovedBytes <= Budget;

				if (bFinished)
				{
					break;
				}
			}

			TotalBytes -= MeshRemovedBytes;
		};

		// Try to free cache 1 memory
		if (!bFinished)
		{
			MUTABLE_CPUPROFILER_SCOPE(EnsureBudgetBelow_FreeCached);	
			// From other live instances first
			for (const FLiveInstance& Instance : LiveInstances)
			{
				if (Instance.Cache == CurrentInstanceCache)
				{
					// Ignore the current live instance.
					continue;
				}

				MUTABLE_CPUPROFILER_SCOPE(EnsureBudgetBelow_FreeCached_GatherAndRemove_Other);
				// Gather all data in the cache for this instance

				TryRemoveFromCache(*Instance.Cache);

				if (bFinished)
				{
					break;
				}
			}
		}

		// From the current live instances. It is more involved: we have to make sure any data we want to free is not also
		// in any cache (0 or 1) position with hit-count > 0.
		if (!bFinished && CurrentInstanceCache)
		{
			MUTABLE_CPUPROFILER_SCOPE(EnsureBudgetBelow_FreeCached_Current);

			TryRemoveFromCache(*CurrentInstanceCache);
		}


		if (!bFinished)
		{
			int64 ExcessBytes = TotalBytes - BudgetBytes;

			if (ExcessBytes > BudgetExcessBytes)
			{
				BudgetExcessBytes = ExcessBytes;

				// We failed to free enough memory. Log this, but try to continue anyway.
				// This is a good place to insert a brakpoint to detect callstacks with memory peaks
				UE_LOG(LogMutableCore, Log, TEXT("Failed to keep memory budget. Budget: %" INT64_FMT ", Current: %" INT64_FMT ", New: %" UINT64_FMT),
					BudgetBytes / 1024, (TotalBytes - AdditionalMemory) / 1024, AdditionalMemory / 1024);
				
				if (bEnableDetailedMemoryBudgetExceededLogging)
				{
					// We won't show correct internal or streaming buffer memory.
					LogWorkingMemory(nullptr);
				}
			}

		}

        return bFinished;
    }

    //---------------------------------------------------------------------------------------------
    void FWorkingMemoryManager::MarkRomUsed( int32 romIndex, const TSharedPtr<const FModel>& pModel )
    {
        check(pModel);

        // If budget is zero, we don't unload anything here, and we assume it is managed somewhere else.
        if (!BudgetBytes)
        {
            return;
        }

        ++RomTick;

        // Update current cache
        {
			FModelCacheEntry* ModelCache = FindModelCache(pModel.Get());
        	
            ModelCache->RomWeights[romIndex].Key++;
            ModelCache->RomWeights[romIndex].Value = RomTick;
        }
    }


	//---------------------------------------------------------------------------------------------
	static void AddMultiValueKeys(FBitWriter& Blob, const TMap< TArray<int32>, FParameterValue >& Multi)
	{
		uint16 Num = uint16(Multi.Num());
		Blob.Serialize(&Num, 2);

		for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
		{
			uint16 RangeNum = uint16(v.Key.Num());
			Blob.Serialize(&RangeNum, 2);
			Blob.Serialize((void*)v.Key.GetData(), RangeNum * sizeof(int32));
		}
	}


	//---------------------------------------------------------------------------------------------
	void GetResourceKey(const TSharedPtr<const FModel>& Model, const FParameters* Params, uint32 ParamListIndex, OP::ADDRESS RootAt, TMemoryTrackedArray<uint8>& ParameterValuesBlob)
	{
		MUTABLE_CPUPROFILER_SCOPE(GetResourceKey);
    	
		if (!Model)
		{
			return;
		}

		const FProgram& Program = Model->GetPrivate()->Program;

		// Find the list of relevant parameters
		const TArray<uint16>* RelevantParams = nullptr;
		if (ParamListIndex < (uint32)Program.ParameterLists.Num())
		{
			RelevantParams = &Program.ParameterLists[ParamListIndex];
		}
		check(RelevantParams);
		if (!RelevantParams)
		{
			return;
		}

		// Generate the relevant parameters blob
		FBitWriterResourceKey Blob(2048*8, true);

		const TArray<FParameterDesc>& ParamDescs = Params->GetPrivate()->Model->GetPrivate()->Program.Parameters;

		// First make a mask with a bit for each relevant parameter. It will be on for parameters included in the blob.
		// A parameter will be excluded from the blob if it has the default value, and no multivalues.
		TBitArray IncludedParameters(0, RelevantParams->Num());
		if (RelevantParams->Num())
		{
			for (int32 IndexIndex = 0; IndexIndex < RelevantParams->Num(); ++IndexIndex)
			{
				int32 ParamIndex = (*RelevantParams)[IndexIndex];
				bool bInclude = Params->GetPrivate()->HasMultipleValues(ParamIndex);
				if (!bInclude)
				{
					bInclude = !(
						Params->GetPrivate()->Values[ParamIndex]
						==
						ParamDescs[ParamIndex].DefaultValue
						);
				}

				IncludedParameters[IndexIndex] = bInclude;
			}
			Blob.SerializeBits(IncludedParameters.GetData(), IncludedParameters.Num());
		}

		// Second: serialize the value of the selected parameters.
		for (int32 IndexIndex = 0; IndexIndex < RelevantParams->Num(); ++IndexIndex)
		{
			int32 ParamIndex = (*RelevantParams)[IndexIndex];
			if (!IncludedParameters[IndexIndex])
			{
				continue;
			}

			int32 DataSize = 0;

			switch (Program.Parameters[ParamIndex].Type)
			{
			case EParameterType::Bool:
				Blob.WriteBit(Params->GetPrivate()->Values[ParamIndex].Get<FParamBoolType>() ? 1 : 0);

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						Blob.WriteBit(v.Value.Get<FParamBoolType>() ? 1 : 0);
					}
				}
				break;

			case EParameterType::Int:
			{
				int32 MaxValue = ParamDescs[ParamIndex].PossibleValues.Num();
				int32 Value = Params->GetPrivate()->Values[ParamIndex].Get<FParamIntType>();
				if (MaxValue)
				{
					// It is an enum
					uint32 LimitedValue = FMath::Clamp( Params->GetIntValueIndex(ParamIndex,Value), 0, MaxValue-1 );
					Blob.SerializeInt(LimitedValue, uint32(MaxValue));
				}
				else
				{
					// It may have any value
					DataSize = sizeof(FParamIntType);
					Blob.Serialize(&Value, DataSize);
				}

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						Value = v.Value.Get<FParamIntType>();
						if (MaxValue)
						{
							// It is an enum
							uint32 LimitedValue = Value;
							Blob.SerializeInt(LimitedValue, uint32(MaxValue));
						}
						else
						{
							// It may have any value
							DataSize = sizeof(FParamIntType);
							Blob.Serialize(&Value, DataSize);
						}
					}
				}
				break;
			}

			case EParameterType::Float:
				DataSize = sizeof(FParamFloatType);
				Blob.Serialize(&Params->GetPrivate()->Values[ParamIndex].Get<FParamFloatType>(), DataSize);

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						Blob.Serialize((void*)&v.Value.Get<FParamFloatType>(), DataSize);
					}
				}
				break;

			case EParameterType::Color:
				DataSize = sizeof(FParamColorType);
				Blob.Serialize(&Params->GetPrivate()->Values[ParamIndex].Get<FParamColorType>(), DataSize);

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						Blob.Serialize((void*)&v.Value.Get<FParamColorType>(), DataSize);
					}
				}
				break;

			case EParameterType::Projector:
			{
				FPackedNormal TempVec;
				const FProjector& Value = Params->GetPrivate()->Values[ParamIndex].Get<FParamProjectorType>();
				Blob.Serialize((void*)&Value.position, sizeof(FVector3f));
				TempVec = FPackedNormal(Value.direction);
				Blob.Serialize(&TempVec, sizeof(FPackedNormal));
				TempVec = FPackedNormal(Value.up);
				Blob.Serialize(&TempVec, sizeof(FPackedNormal));
				Blob.Serialize((void*)&Value.scale, sizeof(FVector3f));
				Blob.Serialize((void*)&Value.projectionAngle, sizeof(float));

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						const FProjector& MultiValue = v.Value.Get<FParamProjectorType>();
						Blob.Serialize((void*)&MultiValue.position, sizeof(FVector3f));
						TempVec = FPackedNormal(MultiValue.direction);
						Blob.Serialize(&TempVec, sizeof(FPackedNormal));
						TempVec = FPackedNormal(MultiValue.up);
						Blob.Serialize(&TempVec, sizeof(FPackedNormal));
						Blob.Serialize((void*)&MultiValue.scale, sizeof(FVector3f));
						Blob.Serialize((void*)&MultiValue.projectionAngle, sizeof(float));
					}
				}
				break;
			}

			case EParameterType::Texture:
			{
				TStrongObjectPtr<UTexture> Object = Params->GetPrivate()->Values[ParamIndex].Get<FParamTextureType>();
				FString Path = Object ? Object->GetPathName() : FString();
				Blob.Serialize(GetData(Path), Path.Len() * sizeof(FString::ElementType));

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						Object = v.Value.Get<FParamTextureType>();
						Path = Object ? Object->GetPathName() : FString();
						Blob.Serialize(GetData(Path), Path.Len() * sizeof(FString::ElementType));
					}
				}
				break;
			}

			case EParameterType::SkeletalMesh:
			{
				TStrongObjectPtr<USkeletalMesh> Object = Params->GetPrivate()->Values[ParamIndex].Get<FParamSkeletalMeshType>();
				FString Path = Object ? Object->GetPathName() : FString();
				Blob.Serialize(GetData(Path), Path.Len() * sizeof(FString::ElementType));

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						Object = v.Value.Get<FParamSkeletalMeshType>();
						Path = Object ? Object->GetPathName() : FString();
						Blob.Serialize(GetData(Path), Path.Len() * sizeof(FString::ElementType));
					}
				}
				break;
			}

			case EParameterType::Material:
			{
				TStrongObjectPtr<UMaterialInterface> Object = Params->GetPrivate()->Values[ParamIndex].Get<FParamMaterialType>();
				FString Path = Object ? Object->GetPathName() : FString();
				Blob.Serialize(GetData(Path), Path.Len() * sizeof(FString::ElementType));

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap< TArray<int32>, FParameterValue >& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair< TArray<int32>, FParameterValue >& v : Multi)
					{
						Object = v.Value.Get<FParamMaterialType>();
						Path = Object ? Object->GetPathName() : FString();
						Blob.Serialize(GetData(Path), Path.Len() * sizeof(FString::ElementType));
					}
				}
				break;
			}

			case EParameterType::Matrix:
			{
				DataSize = sizeof(FMatrix44f);

				const FMatrix44f& Value = Params->GetPrivate()->Values[ParamIndex].Get<FParamMatrixType>();
				Blob.Serialize((void*)&Value, DataSize);

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap<TArray<int32>, FParameterValue>& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair<TArray<int32>, FParameterValue>& MultiValuePair : Multi)
					{
						const FMatrix44f& MultiValue = MultiValuePair.Value.Get<FParamMatrixType>();
						Blob.Serialize((void*)&MultiValue, DataSize);
					}
				}
				break;
			}

			case EParameterType::InstancedStruct:
			{
				const FParamInstancedStructType& Value = Params->GetPrivate()->Values[ParamIndex].Get<FParamInstancedStructType>();

				FInstancedStruct* ValueInstancedStruct = const_cast<FInstancedStruct*>(Value.Get());
				ValueInstancedStruct->Serialize(Blob);

				// Multi-values
				if (Params->GetPrivate()->HasMultipleValues(ParamIndex))
				{
					const TMap<TArray<int32>, FParameterValue>& Multi = Params->GetPrivate()->MultiValues[ParamIndex];
					AddMultiValueKeys(Blob, Multi);
					for (const TPair<TArray<int32>, FParameterValue>& MultiValuePair : Multi)
					{
						const FParamInstancedStructType& MultiValue = MultiValuePair.Value.Get<FParamInstancedStructType>();

						FInstancedStruct* MultiValueInstancedStruct = const_cast<FInstancedStruct*>(MultiValue.Get());
						MultiValueInstancedStruct->Serialize(Blob);
					}
				}
				break;
			}
				
			default:
				// unsupported parameter type
				check(false);
			}
		}
    	
		int32 BlobBytes = Blob.GetNumBytes();
		ParameterValuesBlob.SetNum(BlobBytes);
		FMemory::Memcpy(ParameterValuesBlob.GetData(), Blob.GetData(), BlobBytes);
	}


	FMeshId FSystem::GetMeshId(const TSharedPtr<FMeshIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt)
    {
    	FGeneratedMeshKey NewKey;
    	NewKey.Address = RootAt;

    	int32* Result = Model->GetPrivate()->Program.RelevantParameterList.Find(RootAt);
    	const int32 ParamListIndex = Result ? *Result : INDEX_NONE; 
		GetResourceKey(Model, Params, ParamListIndex, RootAt, NewKey.ParameterValuesBlob);

    	return Registry->Add(NewKey, {});
    }
	
    	
	FImageId FSystem::GetImageId(const TSharedPtr<FImageIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt)
    {
    	FGeneratedImageKey NewKey;
    	NewKey.Address = RootAt;

    	int32* Result = Model->GetPrivate()->Program.RelevantParameterList.Find(RootAt);
    	const int32 ParamListIndex = Result ? *Result : INDEX_NONE; 
    	GetResourceKey(Model, Params, ParamListIndex, RootAt, NewKey.ParameterValuesBlob);

    	return Registry->Add(NewKey, {});
    }

	
	FMaterialId FSystem::GetMaterialId(const TSharedPtr<FMaterialIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt)
    {
    	FGeneratedMaterialKey NewKey;
    	NewKey.Address = RootAt;

    	int32* Result = Model->GetPrivate()->Program.RelevantParameterList.Find(RootAt);
    	const int32 ParamListIndex = Result ? *Result : INDEX_NONE; 
    	GetResourceKey(Model, Params, ParamListIndex, RootAt, NewKey.ParameterValuesBlob);

    	return Registry->Add(NewKey, {});
    }

	
	FSkeletalMeshId FSystem::GetSkeletalMeshId(const TSharedPtr<FSkeletalMeshIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt)
	{
    	FGeneratedSkeletalMeshKey NewKey;
    	NewKey.Address = RootAt;

    	int32* Result = Model->GetPrivate()->Program.RelevantParameterList.Find(RootAt);
    	const int32 ParamListIndex = Result ? *Result : INDEX_NONE; 
    	GetResourceKey(Model, Params, ParamListIndex, RootAt, NewKey.ParameterValuesBlob);

    	return Registry->Add(NewKey, {});
	}
}
