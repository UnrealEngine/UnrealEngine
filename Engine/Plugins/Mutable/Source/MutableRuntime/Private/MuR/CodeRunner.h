// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "MuR/Image.h"
#include "MuR/Layout.h"
#include "MuR/Operations.h"
#include "MuR/RefCounted.h"
#include "MuR/Serialisation.h"
#include "MuR/Settings.h"
#include "MuR/System.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Concepts/SameAs.h"

namespace UE::Mutable::Private::MemoryCounters
{
	struct FStreamingMemoryCounter
	{
		static MUTABLERUNTIME_API std::atomic<SSIZE_T>& Get();
	};
}

namespace  UE::Mutable::Private
{
	class FModel;
	class FParameters;
	class FRangeIndex;

    /** Code execution of the mutable virtual machine. */
    class CodeRunner : public TSharedFromThis<CodeRunner>
    {
		// The private token allows only members or friends to call MakeShared.
		struct FPrivateToken { explicit FPrivateToken() = default; };

	public:
		static TSharedRef<CodeRunner> Create(
				const TSharedRef<FLiveInstance>& InLiveInstance,
				const FSettings&, 
				FSystem*, 
				EExecutionStrategy,
				const FParameters* Params,
				OP::ADDRESS At,
				uint32 LodMask,
				uint8 ExecutionOptions,
				bool bForceLazy,
				FScheduledOp::EType Type);

    	// Private constructor to prevent stack allocation. In general we can not call AsShared() if the lifetime is
		// bounded.
		explicit CodeRunner(
			const TSharedRef<FLiveInstance>& InLiveInstance,	
			FPrivateToken, 
			const FSettings&, 
			FSystem*, 
			EExecutionStrategy,
			const FParameters* Params,
			OP::ADDRESS At,
			uint32 LodMask,
			uint8 ExecutionOptions,
			bool bForceLazy,
			FScheduledOp::EType Type);

    protected:
		struct FProfileContext
		{
			uint32 NumRunOps = 0;
			uint32 RunOpsPerType[int32(EOpType::COUNT)] = {};
		};

	public:
        /** Type of data sometimes stored in the code runner heap to pass info between operation stages. */
        struct FScheduledOpData
        {
			union
			{	
				struct
				{
					float Bifactor;
					int32 Min, Max;
				} Interpolate;

				struct
				{
					int32 Iterations;
					EImageFormat OriginalBaseFormat;
					bool bBlendOnlyOneMip;
				} MultiLayer;

				struct
				{
					uint8 Mip;
					float MipValue;
				} RasterMesh;

				struct
				{
					uint16 SizeX;
					uint16 SizeY;
					uint16 ScaleXEncodedHalf;
					uint16 ScaleYEncodedHalf;
					float MipValue;
				} ImageTransform;

				struct
				{
					uint16 NumElemsToProcess;
					uint8 SourceLOD : 7;
					uint8 bHasBlocksToCompose : 1;
					
					uint8 SourceNumLODs : 7;
					uint8 bSplitInMultipleIterations : 1;
				} MultiCompose;

			};

			TManagedPtr<const FResource> Resource;
        };
	protected:
		// Assertion to know when FScheduledOpData size changes. It is ok to modifiy if needed. 
		static_assert(sizeof(FScheduledOpData) == 4*4+sizeof(TManagedPtr<FResource>), "FScheduledOpData size changed.");
    	
        TSharedPtr<FRangeIndex> BuildCurrentOpRangeIndex( const FScheduledOp&, int32 ParameterIndex);

        void RunCode( const FScheduledOp&, const FParameters*, const TSharedPtr<const FModel>&, uint32 LodMask, bool& bOutFailed);

        void RunCode_Conditional(const FScheduledOp&, const FModel* );
        void RunCode_Switch(const FScheduledOp&, const FModel* );
        void RunCode_Instance(const FScheduledOp&, const FModel*, uint32 LodMask);
        void RunCode_InstanceAddResource(const FScheduledOp&, const TSharedPtr<const FModel>& Model, const FParameters* );

		/** Return false in case of failure. */
        bool RunCode_ConstantResource(const FScheduledOp&, const FModel* );

        void RunCode_Mesh(const FScheduledOp&, const FModel* );
        void RunCode_Image(const FScheduledOp&, const FParameters*, const FModel* );
        void RunCode_Layout(const FScheduledOp&, const FModel* );
        void RunCode_Bool(const FScheduledOp&, const FParameters*, const FModel* );
        void RunCode_Int(const FScheduledOp&, const FParameters*, const FModel* );
        void RunCode_Scalar(const FScheduledOp&, const FParameters*, const FModel* );
        void RunCode_String(const FScheduledOp&, const FParameters*, const FModel* );
        void RunCode_Colour(const FScheduledOp&, const FParameters*, const FModel* );
        void RunCode_Projector(const FScheduledOp&, const FParameters*, const FModel* );
        void RunCode_Matrix(const FScheduledOp&, const FParameters*, const FModel* );
    	void RunCode_Material(const FScheduledOp&, const FParameters*, const FModel* );

    	void RunCodeImageDesc(const FScheduledOp&, const FParameters*);
    
	public:
		struct FExternalResourceId
		{
			/** If it is an image or mesh reference. */
			PASSTHROUGH_ID ReferenceResourceId = PASSTHROUGH_ID_INVALID;

			/** If it is an image or mesh parameter.*/
			UTexture* ImageParameter = nullptr; 
			USkeletalMesh* MeshParameter = nullptr; 
		};

		/** Load an external image asynchronously, returns an event to wait for complition and a cleanup function that must be called once the event has completed. */
		TTuple<UE::Tasks::FTask, TFunction<void()>> LoadExternalImageAsync(FExternalResourceId Id, uint8 MipmapsToSkip, TFunction<void(TManagedPtr<FImage>)>& ResultCallback);
 	    UE::Mutable::Private::FExtendedImageDesc GetExternalImageDesc(UTexture* Id);

		/** Load an external mesh asynchronously, returns an event to wait for complition and a cleanup function that must be called once the event has completed. */
		TTuple<UE::Tasks::FTask, TFunction<void()>> LoadExternalMeshAsync(FExternalResourceId Id, int32 LODIndex, int32 SectionIndex, TFunction<void(TManagedPtr<FMesh>)>& ResultCallback);

		/** Settings that may affect the execution of some operations, like image conversion quality. */
		FSettings Settings;
    	
    	/** Instance whose data is being used by this runner.*/
    	const TSharedRef<FLiveInstance> LiveInstance;

	public:
        /** 
		 * Heap of intermediate data pushed by some instructions and referred by others.
         * It is not released until no operations are pending.
		 */
		TArray<FScheduledOpData> HeapData;
    protected:
		
		/** Image descriptor intermediate results. */
		TMap<OP::ADDRESS, FExtendedImageDesc> ImageDescResults;
		TArray<int32> ImageDescConstantImages; 

		void Run(TUniquePtr<FProfileContext>&& ProfileContext, bool bForceInlineExecution);
		void AbortRun();
	public:

		void StartRun(bool bForceInlineExecution);

		/** */
		const FExtendedImageDesc& GetImageDescResult(OP::ADDRESS ResultAddres);

		//!
		FProgramCache& GetMemory();


		struct FTask
		{
			FTask() {}
			FTask(const FScheduledOp& InOp, TConstArrayView<FScheduledOp> InDeps) 
				: Op(InOp) 
			{
				Deps.Reserve(InDeps.Num());

				for (const FScheduledOp& Dep : InDeps)
				{
					if (Dep.At)
					{
						Deps.Add(Dep);
					}
				}
			}

			FScheduledOp Op;
			TArray<FCacheAddress, TInlineAllocator<3>> Deps;
		};

		class FIssuedTask
		{
		public:
			const FScheduledOp Op;

			UE::Tasks::FTask Event = {};

			FIssuedTask(const FScheduledOp& InOp) : Op(InOp) {}
			virtual ~FIssuedTask() = default;

			/** */
			virtual bool Prepare(CodeRunner*, bool& bOutFailed) { bOutFailed = false; return true; }
			virtual void DoWork() {}

			/** Return true if succeeded. */
			virtual bool Complete(CodeRunner*) = 0;

			/** Return true if the task has been completed. */
			virtual bool IsComplete(CodeRunner*)
			{ 
				return !Event.IsValid() || Event.IsCompleted(); 
			}
		};

		struct FRomLoadOp
		{
			using StreamingDataContainerType = TArray<uint8, FDefaultMemoryTrackingAllocator<MemoryCounters::FStreamingMemoryCounter>>;

			int32 RomIndex = -1;
			FModelReader::FOperationID m_streamID = -1;
			StreamingDataContainerType m_streamBuffer;
			UE::Tasks::FTask Event;
		};

		class FLoadMeshRomTask : public CodeRunner::FIssuedTask
		{
		public:
			FLoadMeshRomTask( 
					const FScheduledOp& InOp, 
					int32 InFirstIndex, 
					EMeshContentFlags InRomContentFlags, 
					EMeshContentFlags InExecutionContentFlags)
				: FIssuedTask(InOp)
				, FirstIndex(InFirstIndex)
				, RomContentFlags(InRomContentFlags)
				, ExecutionContentFlags(InExecutionContentFlags)
			{
			}

			// FIssuedTask interface
			virtual bool Prepare(CodeRunner*, bool& bOutFailed) override;
			virtual bool Complete(CodeRunner*) override;

		private:

			int32 FirstIndex = -1;
			EMeshContentFlags RomContentFlags = EMeshContentFlags::None;
			EMeshContentFlags ExecutionContentFlags = EMeshContentFlags::None;

			TArray<int32, TInlineAllocator<4>> RomIndices;
		};

		class FLoadImageRomsTask : public CodeRunner::FIssuedTask
		{
		public:
			FLoadImageRomsTask(const FScheduledOp& InOp, int32 InImageIndexBegin, int32 InImageIndexEnd)
				: FIssuedTask(InOp)
				, ImageIndexBegin(InImageIndexBegin)
				, ImageIndexEnd(InImageIndexEnd)
			{
			}

			// FIssuedTask interface
			virtual bool Prepare(CodeRunner*, bool& bOutFailed) override;
			virtual bool Complete(CodeRunner*) override;

		private:
 			int32 ImageIndexBegin = -1;
			int32 ImageIndexEnd = -1;

			TArray<int32> RomIndices;
		};

		template <
			typename... DepsTypes
			UE_REQUIRES(UE::CSameAs<typename TDecay<DepsTypes>::Type, FScheduledOp> && ...)
		>
		void AddOp(const FScheduledOp& Op, DepsTypes&&... InDeps)
		{
			constexpr int32 NumDeps = sizeof...(DepsTypes);
			
			if constexpr (NumDeps == 0)
			{
				OpenTasks.Add(Op);
				ScheduledStagePerOp[Op] = Op.Stage + 1;
			}
			else
			{
				FScheduledOp DepsStorage[NumDeps] = {InDeps...};

				ClosedTasks.Add(FTask(Op, TConstArrayView<FScheduledOp>(DepsStorage, NumDeps)));
				ScheduledStagePerOp[Op] = Op.Stage + 1;
				AddChildren(DepsStorage);
			}
			
		}

		void AddOp(const FScheduledOp& Op, TArrayView<const FScheduledOp> InDeps)
		{
			if (!InDeps.Num())
			{
				OpenTasks.Add(Op);
				ScheduledStagePerOp[Op] = Op.Stage + 1;
			}
			else
			{
				ClosedTasks.Emplace(Op, InDeps);
				ScheduledStagePerOp[Op] = Op.Stage + 1;
				AddChildren(InDeps);
			}

		}

    	/** Calculate an approximation of memory used by streaming buffers in this class. */
		int32 GetStreamingMemoryBytes() const
    	{
			return RomLoadOps.GetAllocatedSize();			
    	}
    	
		/** Calculate an approximation of memory used by manging structures in this class. */
		int32 GetInternalMemoryBytes() const
		{
			return sizeof(CodeRunner) 
				+ HeapData.GetAllocatedSize() + ImageDescResults.GetAllocatedSize()
				+ ClosedTasks.GetAllocatedSize() + OpenTasks.GetAllocatedSize() + ScheduledStagePerOp.GetAllocatedSize()
				// this contains smart pointers, approximate size like this:
				+ IssuedTasks.Max() * ( sizeof(FIssuedTask) + 16);
		}

	protected:

		/** Strategy to choose the order of execution of operations. */
		EExecutionStrategy ExecutionStrategy = EExecutionStrategy::None;

		/** If this flag is enabled, issued operation stage that use tasks will be executed in the mutable thread instead of in a generic worker thread. */
		bool bForceSerialTaskExecution = false;

		/** List of pending operations that we don't know if they cannot be run yet because of dependencies. */
		TArray< FTask > ClosedTasks;

		/** List of tasks that can be run because they don't have any unmet dependency. */
		TArray< FScheduledOp > OpenTasks;

		/** For every op, up to what stage it has been scheduled to run. */
		CodeContainer<uint8> ScheduledStagePerOp;

		/** List of tasks that are ready to run concurrently. */
		TArray< TSharedPtr<FIssuedTask> > IssuedTasksOnHold;

		/** List of tasks that have been set to run concurrently and their completion is unknown. */
		TArray< TSharedPtr<FIssuedTask> > IssuedTasks;

	public:

		inline bool LoadBool(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetBool(From);
		}

		inline float LoadInt(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetInt(From);
		}

		inline float LoadScalar(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetScalar(From);
		}

		inline FVector4f LoadColor(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetColor(From);
		}

    	inline FMatrix44f LoadMatrix(const FCacheAddress& From) const
	    {
			return LiveInstance->Cache->GetMatrix(From);
		}

		inline TManagedPtr<const FMaterial> LoadMaterial(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetMaterial(From);
		}

		inline TManagedPtr<const String> LoadString(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetString(From);
		}

		inline FProjector LoadProjector(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetProjector(From);
		}

		inline TManagedPtr<const FMesh> LoadMesh(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetMesh(From);
		}

    	inline TManagedPtr<const FSkeletalMesh> LoadSkeletalMesh(const FCacheAddress& From) const
	    {
			return LiveInstance->Cache->GetSkeletalMesh(From);
		}
    	
		inline TManagedPtr<const FImage> LoadImage(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetImage(From);
		}

		inline TManagedPtr<const FLayout> LoadLayout(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetLayout(From);
		}

		inline TManagedPtr<const FInstance> LoadInstance(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetInstance(From);
		}

		inline TManagedPtr<const FExtensionData> LoadExtensionData(const FCacheAddress& From) const
		{
			return LiveInstance->Cache->GetExtensionData(From);
		}
    	
    	inline TManagedPtr<const FInstancedStruct> LoadInstancedStruct(const FCacheAddress& From) const
	    {
			return LiveInstance->Cache->GetInstancedStruct(From);
		}

		inline void StoreValidDesc(const FCacheAddress& To)
		{
			LiveInstance->Cache->SetValidDesc(To);
		}

		inline void StoreBool(const FCacheAddress& To, bool Value)
		{
			LiveInstance->Cache->SetBool(To, Value);
		}

		inline void StoreInt(const FCacheAddress& To, int32 Value)
		{
			LiveInstance->Cache->SetInt(To, Value);
		}

		inline void StoreScalar(const FCacheAddress& To, float Value)
		{
			LiveInstance->Cache->SetScalar(To, Value);
		}

		inline void StoreString(const FCacheAddress& To, TManagedPtr<const String> Value)
		{
			LiveInstance->Cache->SetString(To, Value);
		}

		inline void StoreColor(const FCacheAddress& To, const FVector4f& Value)
		{
			LiveInstance->Cache->SetColour(To, Value);
		}

    	inline void StoreMatrix(const FCacheAddress& To, const FMatrix44f& Value)
		{
			LiveInstance->Cache->SetMatrix(To, Value);
		}

		inline void StoreMaterial(const FCacheAddress& To, TManagedPtr<const FMaterial> Value)
		{
			LiveInstance->Cache->SetMaterial(To, Value);
		}
    	
		inline void StoreProjector(const FCacheAddress& To, const FProjector& Value)
		{
			LiveInstance->Cache->SetProjector(To, Value);
		}

		inline void StoreMesh(const FCacheAddress& To, const TManagedPtr<const FMesh>& Resource)
		{
			LiveInstance->Cache->SetMesh(To, Resource);
		}

    	inline void StoreSkeletalMesh(const FCacheAddress& To, TManagedPtr<const FSkeletalMesh> Resource)
		{
			LiveInstance->Cache->SetSkeletalMesh(To, Resource);
		}
    	
		inline void StoreImage(const FCacheAddress& To, const TManagedPtr<const FImage>& Resource)
		{
			LiveInstance->Cache->SetImage(To, Resource);
		}

		inline void StoreLayout(const FCacheAddress& To, const TManagedPtr<const FLayout>& Resource)
		{
			LiveInstance->Cache->SetLayout(To, Resource);
		}

		inline void StoreInstance(const FCacheAddress& To, const TManagedPtr<const FInstance>& Resource)
		{
			LiveInstance->Cache->SetInstance(To, Resource);
		}

		inline void StoreExtensionData(const FCacheAddress& To, const TManagedPtr<const FExtensionData>& Resource)
		{
			LiveInstance->Cache->SetExtensionData(To, Resource.ToStrongRef());
		}

		inline void StoreInstancedStruct(const FCacheAddress& To, const TManagedPtr<const FInstancedStruct>& Resource)
		{
			LiveInstance->Cache->SetInstancedStruct(To, Resource.ToStrongRef());
		}
    	
		inline TManagedPtr<FImage> CreateImage(uint32 SizeX, uint32 SizeY, uint32 Lods, EImageFormat Format, EInitializationType Init)
		{
			TManagedPtr<FImage> Result = CreateImageImp(SizeX, SizeY, Lods, Format, Init);
			return Result;
		}

		TManagedPtr<FImage> CreateImageLike( const FImage* Ref, EInitializationType Init)
		{
			TManagedPtr<FImage> Result = CreateImageImp(Ref->GetSizeX(), Ref->GetSizeY(), Ref->GetLODCount(), Ref->GetFormat(), Init);
			return Result;
		}

		inline TManagedPtr<FImage> CloneOrTakeOver(TManagedPtr<const FImage>&& Resource)
		{
			System->WorkingMemoryManager.CheckRunnerThread();
	
			TManagedPtr<FImage> Result;
			if (!Resource.IsUniqueReference())
			{
				uint32 DataSize = Resource->GetDataSize();
				EnsureBudgetBelow(DataSize);
				Result = Resource->Clone();
			}
			else
			{
				Result = ConstCastManagedPtr<FImage>(Resource);
			}

			Resource = nullptr;
			return Result;
		}

		[[nodiscard]] inline TManagedPtr<FMesh> CreateMesh(int32 BudgetReserveSize = 0)
		{
			System->WorkingMemoryManager.CheckRunnerThread();

			EnsureBudgetBelow(BudgetReserveSize);

			TManagedPtr<FMesh> Result = MakeManaged<FMesh>();
			return Result;
		}

		[[nodiscard]] inline TManagedPtr<FMesh> CloneOrTakeOver(TManagedPtr<const FMesh>&& Resource)
		{
			System->WorkingMemoryManager.CheckRunnerThread();

			TManagedPtr<FMesh> Result;
			if (!Resource.IsUniqueReference())
			{
				const int32 ResourceDataSize = Resource->GetDataSize();
				Result = CreateMesh(ResourceDataSize); 
				Result->CopyFrom(*Resource);
			}
			else
			{
				Result = ConstCastManagedPtr<FMesh>(Resource);
			}

			Resource = nullptr;
			return Result;
		}

    	template<typename T>
		TPassthroughObjectPtr<T> FindPassthrough(PASSTHROUGH_ID Id)
		{
			if (LiveInstance->PassthroughObjectLoader)
			{
				TPassthroughObjectPtr<T> PassthroughObject = LiveInstance->PassthroughObjectLoader->Find<T>(Id);
				check(PassthroughObject); // Object not discovered in the CodeRunnerBegin.
				
				return PassthroughObject;
			}
			else
			{
				return TPassthroughObjectPtr<T>(Id);
			}
		}
    	
		/** This flag is turned on when a streaming error or similar happens. Results are not usable.
		* This should only happen in-editor.
		*/
		bool bUnrecoverableError = false;

		FSystem* System = nullptr;
		TSharedPtr<const FModel> Model = nullptr;
		const FParameters* Params = nullptr;
		uint32 LODMask = 0;

    	TSharedPtr<FExternalResourceProvider> ExternalResourceProvider;
    
    private:
    	
    	inline TManagedPtr<FImage> CreateImageImp(uint32 SizeX, uint32 SizeY, uint32 Lods, EImageFormat Format, EInitializationType Init)
    	{
    		System->WorkingMemoryManager.CheckRunnerThread();
			
    		// Make room in the budget
    		uint32 DataSize = FImage::CalculateDataSize(SizeX, SizeY, Lods, Format);
    		EnsureBudgetBelow(DataSize);

    		// Create it
    		TManagedPtr<FImage> Result = MakeManaged<FImage>(SizeX, SizeY, Lods, Format, Init);
    		return Result;
    	}
    	
    	bool EnsureBudgetBelow( uint64 AdditionalMemory ) const
	    {
    		check(System)
    		return System->WorkingMemoryManager.EnsureBudgetBelow(AdditionalMemory, LiveInstance->Cache);
    	}
    	
    	void MarkRomUsed( int32 InRomIndex);

    	FWorkingMemoryManager::FModelCacheEntry* GetModelCache() const;
    	
    	struct FRomLoadOps
    	{
   		private:
    		/** Rom read operations already in progress. */
    		TArray<FRomLoadOp> RomLoadOps;

			CodeRunner* Runner;

    	public:

			FRomLoadOps(CodeRunner& InRunner)
			{
				Runner = &InRunner;
			}

    		FRomLoadOp* Find(const int32 RomIndex)
    		{
    			for (FRomLoadOp& RomLoadOp : RomLoadOps)
    			{
    				if (RomLoadOp.RomIndex == RomIndex)
    				{
    					return &RomLoadOp;
    				}
    			}

    			return nullptr;
    		}
    	
    		FRomLoadOp& Create(const int32 RomIndex)
    		{
    			for (FRomLoadOp& RomLoadOp : RomLoadOps)
    			{
    				if (RomLoadOp.RomIndex == -1)
    				{
    					RomLoadOp.RomIndex = RomIndex;
    					return RomLoadOp;
    				}
    			}

    			FRomLoadOp& RomLoadOp = RomLoadOps.AddDefaulted_GetRef();
    			RomLoadOp.RomIndex = RomIndex;

    			return RomLoadOp;
    		}

    		void Remove(FRomLoadOp& RomLoadOp)
    		{
    			RomLoadOp.RomIndex = -1;
                RomLoadOp.m_streamBuffer.Empty();
                RomLoadOp.Event = {};
            }

    		int32 GetAllocatedSize() const
    		{
    			int32 Result = 0;
			
    			for (const FRomLoadOp& RomLoadOp : RomLoadOps)
    			{
    				Result += RomLoadOp.m_streamBuffer.GetAllocatedSize();
    			}

    			return Result;
    		}
    	};
    	
    	FRomLoadOps RomLoadOps = FRomLoadOps(*this);
    	    	
		void AddChildren(TArrayView<const FScheduledOp> Deps);
		//void AddChildren(const FScheduledOp& Deps);

		/** Try to create a concurrent task for the given op. Return null if not possible. */
		TSharedPtr<FIssuedTask> IssueOp(FScheduledOp item);

		/** Update debug stats. */
		void UpdateTraces();

		/** */
		bool ShouldIssueTask() const;

		/** */
		void LaunchIssuedTask(const TSharedPtr<FIssuedTask>& TaskToIssue, bool& bOutFailed);
    };


	/** Helper function to create the memory-tracked image operator. */
	extern FImageOperator MakeImageOperator(CodeRunner* Runner);

	
	TSharedPtr<FRangeIndex> BuildCurrentOpRangeIndex(const FScheduledOp& Item, const FParameters& Params, const FModel& InModel, FProgramCache& ProgramCache, int32 ParameterIndex);
}

#if MUTABLE_DEBUG_CODERUNNER_TASK_SCHEDULE_CALLSTACK
namespace UE::Mutable::Private::Private
{
	FString DumpItemScheduledCallstack(const FScheduledOp& Item);
}
#endif

