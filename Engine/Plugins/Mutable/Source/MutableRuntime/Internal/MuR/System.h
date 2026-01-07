// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Image.h"
#include "MuR/Mesh.h"
#include "MuR/Instance.h"
#include "MuR/RefCounted.h"
#include "MuR/Settings.h"
#include "MuR/Types.h"
#include "MuR/SystemTypes.h"
#include "MuR/MemoryCounters.h"
#include "MuR/Operations.h"
#include "MuR/MutableString.h"
#include "MuR/Model.h"
#include "MuR/Material.h"
#include "MuR/Parameters.h"
#include "MuR/MutableTrace.h"
#include "MuR/ManagedPointer.h"

#include "SkeletalMesh.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "HAL/Platform.h"

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
#include "HAL/Thread.h"
#include "HAL/PlatformTLS.h"
#endif

#include "System.generated.h"

class UTexture;
class USkeletalMesh;

#define UE_API MUTABLERUNTIME_API


/** If set to 1, this enables some expensive Unreal Insights traces, but can lead to 5x slower mutable operation.
* Other cheaper traces are enabled at all times.
*/
#define UE_MUTABLE_ENABLE_SLOW_TRACES	0


/** Despite being an UEnum, this is not always version-serialized (in MutableTools).
 * Beware of changing the enum options or order.
 */
UENUM()
enum class ETextureCompressionStrategy : uint8
{
	/** Don't change the generated format. */
	None,

	/** If a texture depends on run-time parameters for an object state, don't compress. */
	DontCompressRuntime,

	/** Never compress the textures for this state. */
	NeverCompress
};

MUTABLE_DEFINE_ENUM_SERIALISABLE(ETextureCompressionStrategy);


namespace UE::Mutable::Private
{
	// Forward references
	class FModel;
	class FModelReader;
	class FParameters;
    class FMesh;
	class FExtensionDataStreamer;
	

	/** */
	enum class EExecutionStrategy : uint8
	{
		/** Undefined. */
		None = 0,

		/** Always try to run operations that reduce working memory first. */
		MinimizeMemory,

		/** Always try to run operations that unlock more operations first. */
		MaximizeConcurrency,

		/** Utility value with the number of error types. */
		Count
	};


    /** Interface to request external images used as parameters. */
    class FExternalResourceProvider
    {
    public:
        //! Ensure virtual destruction
        virtual ~FExternalResourceProvider() = default;

        /** Returns the completion event and a cleanup function that must be called once event is completed. */
		virtual TTuple<UE::Tasks::FTask, TFunction<void()>> GetImageAsync(UTexture* Texture, uint8 MipmapsToSkip, TFunction<void(UE::Mutable::Private::TManagedPtr<FImage>)>& ResultCallback) = 0;
		virtual TTuple<UE::Tasks::FTask, TFunction<void()>> GetReferencedImageAsync(int32 Id, uint8 MipmapsToSkip, TFunction<void(UE::Mutable::Private::TManagedPtr<FImage>)>& ResultCallback) { check(false); return {}; }

		virtual FExtendedImageDesc GetImageDesc(UTexture* Texture) = 0;

		/** Returns the completion event and a cleanup function that must be called once event is completed. */
		virtual TTuple<UE::Tasks::FTask, TFunction<void()>> GetMeshAsync(USkeletalMesh* SkeleltalMesh, int32 InLODIndex, int32 InSectionIndex, TFunction<void(UE::Mutable::Private::TManagedPtr<FMesh>)>& ResultCallback) = 0;
    };

	
		// Call the tick of the LLM system (we do this to simulate a frame since the LLM system is not entirelly designed to run over a program)
	inline void UpdateLLMStats()
	{
		// This code will only be compiled (and ran) if the global definition to enable LLM tracking is set to 1 for the host program
		// Ex : 			GlobalDefinitions.Add("LLM_ENABLED_IN_CONFIG=1");
#if ENABLE_LOW_LEVEL_MEM_TRACKER && IS_PROGRAM
		FLowLevelMemTracker& MemTracker = FLowLevelMemTracker::Get();
		if (MemTracker.IsEnabled())
		{
			MemTracker.UpdateStatsPerFrame();
		}
#endif
	}

	constexpr uint64 AllParametersMask = TNumericLimits<uint64>::Max();
 
	/** ExecutinIndex stores the location inside all ranges of the execution of a specific
	* operation. The first integer on each pair is the dimension/range index in the program
	* array of ranges, and the second integer is the value inside that range.
	* The vector order is undefined.
	*/
	class ExecutionIndex : public  TArray<TPair<int32, int32>>
	{
	public:
		//! Set or add a value to the index
		void SetFromModelRangeIndex(uint16 FRangeIndex, int32 RangeValue)
		{
			SizeType Index = IndexOfByPredicate([=](const ElementType& v) { return v.Key >= FRangeIndex; });
			if (Index != INDEX_NONE && (*this)[Index].Key == FRangeIndex)
			{
				// Update
				(*this)[Index].Value = RangeValue;
			}
			else
			{
				// Add new
				Push(ElementType(FRangeIndex, RangeValue));
			}
		}

		//! Get the value of the index from the range index in the model.
		int32 GetFromModelRangeIndex(int32 ModelRangeIndex) const
		{
			for (const TPair<int32, int32>& e : *this)
			{
				if (e.Key == ModelRangeIndex)
				{
					return e.Value;
				}
			}
			return 0;
		}
	};

	//! Container that stores data per executable code operation (indexed by address and execution
	//! index).
	template<class DATA>
	class CodeContainer
	{
		using MemoryCounter = MemoryCounters::FInternalMemoryCounter;
		using ArrayDataContainerType = TArray<DATA, FDefaultMemoryTrackingAllocator<MemoryCounter>>;
		using MapDataContainerType = TMap<FCacheAddress, DATA, FDefaultMemoryTrackingSetAllocator<MemoryCounter>>;

	public:
		void resize(size_t s)
		{
			m_index0.SetNumZeroed(s);
		}

		uint32 size_code() const
		{
			return uint32(m_index0.Num());
		}

		void clear()
		{
			m_index0.Empty();
			m_otherIndex.Empty();
		}

		inline void erase(const FCacheAddress& at)
		{
			if (at.ExecutionIndex == 0 && at.ExecutionOptions == 0 && at.Type == FScheduledOp::EType::Full)
			{
				m_index0[at.At] = nullptr;
			}
			else
			{
				m_otherIndex.Remove(at);
			}
		}

		inline DATA get(const FCacheAddress& at) const
		{
			if (at.ExecutionIndex == 0 && at.ExecutionOptions == 0 && at.Type == FScheduledOp::EType::Full)
			{
				if (at.At < uint32(m_index0.Num()))
				{
					return m_index0[at.At];
				}
				else
				{
					return 0;
				}
			}
			else
			{
				const DATA* it = m_otherIndex.Find(at);
				if (it)
				{
					return *it;
				}
			}
			return 0;
		}

		inline DATA* get_ptr(const FCacheAddress& at)
		{
			if (at.ExecutionIndex == 0 && at.ExecutionOptions == 0 && at.Type == FScheduledOp::EType::Full)
			{
				if (at.At < uint32(m_index0.Num()))
				{
					return &m_index0[at.At];
				}
				else
				{
					return nullptr;
				}
			}
			else
			{
				DATA* it = m_otherIndex.Find(at);
				if (it)
				{
					return it;
				}
			}
			return nullptr;
		}

		inline const DATA* get_ptr(const FCacheAddress& at) const
		{
			if (at.ExecutionIndex == 0 && at.ExecutionOptions == 0 && at.Type == FScheduledOp::EType::Full)
			{
				if (at.At < uint32(m_index0.Num()))
				{
					return &m_index0[at.At];
				}
				else
				{
					return nullptr;
				}
			}
			else
			{
				const DATA* it = m_otherIndex.Find(at);
				if (it)
				{
					return it;
				}
			}
			return nullptr;
		}

		inline DATA& operator[](const FCacheAddress& at)
		{
			if (at.ExecutionIndex == 0 && at.ExecutionOptions == 0 && at.Type == FScheduledOp::EType::Full)
			{
				return m_index0[at.At];
			}
			else
			{
				return m_otherIndex.FindOrAdd(at);
			}
		}

		inline const DATA& operator[](const FCacheAddress& at) const
		{
			if (at.ExecutionIndex == 0 && at.ExecutionOptions == 0 && at.Type == FScheduledOp::EType::Full)
			{
				return m_index0[at.At];
			}
			else
			{
				return m_otherIndex[at];
			}
		}

		struct iterator
		{
		private:
			friend class CodeContainer<DATA>;

			const CodeContainer<DATA>* container;
			typename CodeContainer<DATA>::ArrayDataContainerType::TIterator it0;
			typename CodeContainer<DATA>::MapDataContainerType::TIterator it1;

			iterator(CodeContainer<DATA>* InContainer)
				: container(InContainer)
				, it0(InContainer->m_index0.CreateIterator())
				, it1(InContainer->m_otherIndex.CreateIterator())
			{
			}

		public:

			inline void operator++(int)
			{
				if (it0)
				{
					++it0;
				}
				else
				{
					++it1;
				}
			}

			iterator operator++()
			{
				if (it0)
				{
					++it0;
				}
				else
				{
					++it1;
				}
				return *this;
			}

			inline bool operator!=(const iterator& o) const
			{
				return it0 != o.it0 || it1 != o.it1;
			}

			inline DATA& operator*()
			{
				if (it0)
				{
					return *it0;
				}
				else
				{
					return it1->Value;
				}
			}

			inline FCacheAddress get_address() const
			{
				if (it0)
				{
					return { uint32_t(it0.GetIndex()), 0, 0};
				}
				else
				{
					return it1->Key;
				}
			}

			inline bool IsValid() const
			{
				return bool(it0) || bool(it1);
			}
		};

		inline iterator begin()
		{
			iterator it(this);
			return it;
		}

		inline int32 GetAllocatedSize() const
		{
			return m_index0.GetAllocatedSize()
				+ m_otherIndex.GetAllocatedSize();
		}
	private:
		// For index 0
		ArrayDataContainerType m_index0;

		// For index>0
		MapDataContainerType m_otherIndex;
	};


	/** Interface for storage of data while Mutable code is being executed. */
	class FProgramCache
	{
	public:
		TMemoryTrackedArray<ExecutionIndex, TInlineAllocator<4, AllocType>> m_usedRangeIndices;

		/** Runtime data for each program op. */
		struct FOpExecutionData
		{
			uint16 OpHitCount;

			/** Enabled if the op descriptor has been calculated. */
			uint8 IsDescCacheValid : 1;
			uint8 IsValueValid : 1;
			uint8 IsCacheLocked : 1;

			/** The operation DATA_TYPE. */
			EDataType DataType;

			/** The position in the type-specific array where the result data is stored. 
			* 0 means index not valid.
			* For small types like bool, int and float, the actual value is the index, instead of having their own array.
			*/
			union
			{
				int32 DataTypeIndex;
				float ScalarResult;
			};
		};

		/** Cached resources while the program is executing. 
		* first value of the pair:
		* 0 : value not valid (not set).
		* 1 : valid, not worth freeing for memory
		* 2 : valid, worth freeing
		*/
		CodeContainer<FOpExecutionData> OpExecutionData;


		/** */

		TMemoryTrackedArray<TManagedWeakPtr<const FLayout>> LayoutResults;
		TMemoryTrackedArray<TManagedWeakPtr<const FInstance>> InstanceResults;
		TMemoryTrackedArray<TManagedWeakPtr<const String>> StringResults;
		TMemoryTrackedArray<TManagedWeakPtr<const FExtensionData>> ExtensionDataResults;
		TMemoryTrackedArray<TManagedWeakPtr<const FInstancedStruct>> InstancedStructResults;
		TMemoryTrackedArray<TManagedWeakPtr<const FMaterial>> MaterialResults;
		TMemoryTrackedArray<TManagedWeakPtr<const FSkeletalMesh>> SkeletalMeshResults;

		TMemoryTrackedArray<TManagedWeakPtr<const FImage>> ImageResults;
		TMemoryTrackedArray<TManagedWeakPtr<const FMesh>> MeshResults;
		
		/** Storage for strong references. Size of Strong Results is the same as the weak. */
		TMemoryTrackedArray<TManagedPtr<const FImage>> StrongImageResults;
		TMemoryTrackedArray<TManagedPtr<const FMesh>> StrongMeshResults;

		//TMemoryTrackedArray<TManagedPtr<const FResource>> ResourceResults;
		//TMemoryTrackedArray<TManagedPtr<const FResource>> WeakResourceResults;

		TMemoryTrackedArray<FVector4f> ColorResults;
		TMemoryTrackedArray<FProjector> ProjectorResults;
		TMemoryTrackedArray<FMatrix44f> MatrixResults;

		/** */
		inline const ExecutionIndex& GetRangeIndex(uint32_t i)
		{
			// Make sure we have the default element.
			if (m_usedRangeIndices.IsEmpty())
			{
				m_usedRangeIndices.Push(ExecutionIndex());
			}

			check(i < uint32_t(m_usedRangeIndices.Num()));
			return m_usedRangeIndices[i];
		}

		//!
		inline uint32 GetRangeIndexIndex(const ExecutionIndex& rangeIndex)
		{
			if (rangeIndex.IsEmpty())
			{
				return 0;
			}

			// Make sure we have the default element.
			if (m_usedRangeIndices.IsEmpty())
			{
				m_usedRangeIndices.Push(ExecutionIndex());
			}

			// Look for or add the new element.
			int32 ElemIndex = m_usedRangeIndices.Find(rangeIndex);
			if (ElemIndex != INDEX_NONE)
			{
				return ElemIndex;
			}

			m_usedRangeIndices.Push(rangeIndex);
			return uint32_t(m_usedRangeIndices.Num()) - 1;
		}

		void Init(uint32 Size)
		{
			// This clear would prevent live update cache reusal
			//OpExecutionData.clear();

			OpExecutionData.resize(Size);

			if (ColorResults.IsEmpty())
			{
				// Insert dafault/null values

				LayoutResults.Emplace();
				InstanceResults.Emplace();
				StringResults.Emplace();
				ExtensionDataResults.Emplace();
				MaterialResults.Emplace();
				SkeletalMeshResults.Emplace();
				InstancedStructResults.Add({});

				ImageResults.Emplace();
				MeshResults.Emplace();
				
				StrongImageResults.Emplace();
				StrongMeshResults.Emplace();
	
				ColorResults.Emplace();
				MatrixResults.Emplace();
				ProjectorResults.Emplace();
			}

			for (TManagedPtr<const FImage>& StrongImagePtr : StrongImageResults)
			{
				StrongImagePtr = nullptr;
			}

			for (TManagedPtr<const FMesh>& StrongMeshPtr : StrongMeshResults)
			{
				StrongMeshPtr = nullptr;
			}

			StrongImageResults[0] = MakeManagedNull<const FImage>();
			StrongMeshResults[0] = MakeManagedNull<const FMesh>();

		}

		bool IsValid(const FCacheAddress& Address) const
		{
			if (Address.At == 0 || Address.At>=OpExecutionData.size_code())
			{
				return false;
			}

			const FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data)
			{
				return false;
			}

			// Is it a desc data query?
			switch (Address.Type)
			{
			case FScheduledOp::EType::Full:
			{
				// Resource validity cannot be checked with this method. See 
				// AquireCachedResult and AquireCachedResultSet.
				//check(Data->DataType != EDataType::Mesh && Data->DataType != EDataType::Image);
				return Data->IsValueValid;
			}
			case FScheduledOp::EType::ImageDesc:
			{
				return Data->IsDescCacheValid;
			}
			default:
				unimplemented();
				return false;
			}
		}

		/** */
		void CheckHitCountsCleared()
		{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			//MUTABLE_CPUPROFILER_SCOPE(CheckHitCountsCleared);

			//int32 IncorrectCount = 0;
			//CodeContainer<int>::iterator it = m_opHitCount.begin();
			//for (; it.IsValid(); ++it)
			//{
			//	int32 Count = *it;
			//	if (Count>0 && Count < UE_MUTABLE_CACHE_COUNT_LIMIT)
			//	{
			//		// We don't manage the hitcounts of small types that don't use much memory
			//		if (m_resources[it.get_address()].Key==2)
			//		{
			//			// Op hitcount should have reached 0, otherwise, it means we requested an operation but never read 
			//			// the result.
			//			++IncorrectCount;
			//		}
			//	}
			//}

			//if (IncorrectCount > 0)
			//{
			//	UE_LOG(LogMutableCore, Log, TEXT("The op-hit-count didn't hit 0 for %5d operations. This may mean that too much memory is cached."), IncorrectCount);
			//	//check(false);
			//}
#endif
		}


		void Clear()
		{
			MUTABLE_CPUPROFILER_SCOPE(ProgramCacheClear);

			uint32 CodeSize = OpExecutionData.size_code();
			OpExecutionData.clear();
			OpExecutionData.resize(CodeSize);
		}


		void ClearDescCache()
		{
			MUTABLE_CPUPROFILER_SCOPE(ProgramDescCacheClear);

			CodeContainer<FProgramCache::FOpExecutionData>::iterator it = OpExecutionData.begin();
			for (; it.IsValid(); ++it)
			{
				(*it).IsDescCacheValid = false;
			}
		}


		bool GetBool(FCacheAddress Address)
		{
			if (!Address.At) 
			{
				return false;
			}

			const FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data)
			{
				return false;
			}

			check(Data->DataType == EDataType::Bool);
			return Data->DataTypeIndex != 0;
		}

		float GetScalar(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return 0.0f;
			}

			const FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data)
			{
				return 0.0f;
			}

			check(Data->DataType == EDataType::Scalar);
			return Data->ScalarResult;
		}

		int32 GetInt(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return 0;
			}


			const FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data) 
			{
				return 0;
			}

			check(Data->DataType == EDataType::Int);
			return Data->DataTypeIndex;
		}

		FVector4f GetColour(FCacheAddress Address)
		{
			if (!Address.At) 
			{
				return FVector4f();
			}

			const FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data)
			{
				return FVector4f();
			}

			check(Data->DataType == EDataType::Color);
			return ColorResults[Data->DataTypeIndex];
		}

		FMatrix44f GetMatrix(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return FMatrix44f::Identity;
			}

			const FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data) 
			{
				return FMatrix44f::Identity;
			}

			check(Data->DataType == EDataType::Matrix);
			return MatrixResults[Data->DataTypeIndex];
		}

		TManagedPtr<const FMaterial> GetMaterial(FCacheAddress at)
		{
			if (!at.At)
			{
				return MakeManaged<FMaterial>();
			}
			const FOpExecutionData* Data = OpExecutionData.get_ptr(at);
			if (!Data)
			{
				return MakeManaged<FMaterial>();
			}

			check(Data->DataType == EDataType::Material);
			TManagedPtr<const FMaterial> FoundMaterial = MaterialResults[Data->DataTypeIndex].Pin();
			check(FoundMaterial);

			if (!FoundMaterial)
			{
				return MakeManaged<FMaterial>();
			}
			
			return FoundMaterial;
		}

		FProjector GetProjector(FCacheAddress at)
		{
			if (!at.At) return FProjector();
			const FOpExecutionData* Data = OpExecutionData.get_ptr(at);
			if (!Data) return FProjector();

			check(Data->DataType == EDataType::Projector);
			return ProjectorResults[Data->DataTypeIndex];
		}


		TManagedPtr<const FInstance> GetInstance(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return nullptr;
			}

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data)
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::Instance);
			TManagedPtr<const FInstance> Result = InstanceResults[Data->DataTypeIndex].Pin();

			// We need to decrease the hit-count even if the result is null.
			check(Data->OpHitCount > 0);

			--Data->OpHitCount;
			if (Data->OpHitCount == 0 && !Data->IsCacheLocked)
			{
				Data->IsValueValid = false;
				InstanceResults[Data->DataTypeIndex] = nullptr;
			}

			return Result;
		}


		TManagedPtr<const FImage> GetImage(FCacheAddress Address)
		{
			if (!Address.At || Address.At >= OpExecutionData.size_code())
			{
				return nullptr;
			}
			
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data) 
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::Image);
			TManagedPtr<const FImage> Result = StrongImageResults[Data->DataTypeIndex];

			// We need to decrease the hit-count even if the result is null.
			check(Data->OpHitCount > 0);

			--Data->OpHitCount;
			if (Data->OpHitCount == 0)
			{
				// If this is the last cached reference, now Result is the only reference, which is given 
				// to the calling code. 
				if (!Data->IsCacheLocked)
				{
					ImageResults[Data->DataTypeIndex] = nullptr;
				}

				StrongImageResults[Data->DataTypeIndex] = nullptr;
			}

			return Result;
		}

		TManagedPtr<const FMesh> GetMesh(FCacheAddress Address)
		{
			if (!Address.At || Address.At >= OpExecutionData.size_code()) 
			{
				return nullptr;
			}

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data) 
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::Mesh);
			TManagedPtr<const FMesh> Result = StrongMeshResults[Data->DataTypeIndex];

			// We need to decrease the hit-count even if the result is null.
			check(Data->OpHitCount > 0);

			--Data->OpHitCount;
			if (Data->OpHitCount == 0 && !Data->IsCacheLocked)
			{
				// If this is the last cached reference, now Result is the only reference, which is given 
				// to the calling code. 
				if (!Data->IsCacheLocked)
				{
					MeshResults[Data->DataTypeIndex] = nullptr;
				}

				StrongMeshResults[Data->DataTypeIndex] = nullptr;
			}

			return Result;
		}

		TManagedPtr<const FSkeletalMesh> GetSkeletalMesh(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return nullptr;
			}

			if (Address.At >= OpExecutionData.size_code())
			{
				return nullptr;
			}

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data) 
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::SkeletalMesh);
			TManagedPtr<const FSkeletalMesh> Result = SkeletalMeshResults[Data->DataTypeIndex].Pin();

			// We need to decrease the hit-count even if the result is null.
			check(Data->OpHitCount > 0);

			--Data->OpHitCount;
			if (Data->OpHitCount == 0 && !Data->IsCacheLocked)
			{
				Data->IsValueValid = false;
				SkeletalMeshResults[Data->DataTypeIndex] = nullptr;
			}

			return Result;
		}
		
		TManagedPtr<const FLayout> GetLayout(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return nullptr;
			}

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data)
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::Layout);
			return LayoutResults[Data->DataTypeIndex].Pin();
		}


		TManagedPtr<const String> GetString(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return nullptr;
			}
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data) 
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::String);
			return StringResults[Data->DataTypeIndex].Pin();
		}


		TManagedPtr<const FExtensionData> GetExtensionData(FCacheAddress Address)
		{
			if (!Address.At) 
			{
				return nullptr;
			}

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data)
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::ExtensionData);
			return ExtensionDataResults[Data->DataTypeIndex].Pin();
		}
		
		TManagedPtr<const FInstancedStruct> GetInstancedStruct(FCacheAddress Address)
		{
			if (!Address.At) 
			{
				return nullptr;
			}

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			if (!Data) 
			{
				return nullptr;
			}

			check(Data->DataType == EDataType::InstancedStruct);
			TManagedPtr<const FInstancedStruct> Result = InstancedStructResults[Data->DataTypeIndex].Pin();

			check(Result);
			check(Result->IsValid());

			return Result;
		}
		
		
		void SetValidDesc(FCacheAddress at)
		{
			check(at.Type == FScheduledOp::EType::ImageDesc);
			check(at.At < OpExecutionData.size_code());
			FOpExecutionData& Data = OpExecutionData[at];
			Data.IsDescCacheValid = true;
		}

		void SetBool(FCacheAddress at, bool v)
		{
			check(at.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(at);
			check(Data->DataType == EDataType::Bool || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Bool;
			Data->DataTypeIndex = v;
			Data->IsValueValid = true;
		}

		void SetInt(FCacheAddress at, int32 v)
		{
			check(at.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(at);
			check(Data->DataType == EDataType::Int || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Int;
			Data->DataTypeIndex = v;
			Data->IsValueValid = true;
		}

		void SetScalar(FCacheAddress Address, float v)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Scalar || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Scalar;
			Data->ScalarResult = v;
			Data->IsValueValid = true;
		}

		void SetColour(FCacheAddress Address, const FVector4f& v)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Color || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Color;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = ColorResults.Num();
				ColorResults.Add(v);
			}
			else
			{
				ColorResults[Data->DataTypeIndex] = v;
			}
			check(Data->DataTypeIndex != 0);
		}

		void SetMatrix(FCacheAddress Address, const FMatrix44f& v)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Matrix || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Matrix;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = MatrixResults.Num();
				MatrixResults.Add(v);
			}
			else
			{
				MatrixResults[Data->DataTypeIndex] = v;
			}
			check(Data->DataTypeIndex != 0);
		}

		void SetMaterial(FCacheAddress Address, const TManagedPtr<const FMaterial>& Value)
		{
			check(Value);		// All material pointers provided must be valid
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Material || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Material;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = MaterialResults.Num();
				MaterialResults.Add(Value.ToWeakPtr());
			}
			else
			{
				MaterialResults[Data->DataTypeIndex] = Value.ToWeakPtr();
			}
			check(Data->DataTypeIndex != 0);
		}
		
		void SetProjector(FCacheAddress Address, const FProjector& v)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Projector || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Projector;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = ProjectorResults.Num();
				ProjectorResults.Add(v);
			}
			else
			{
				ProjectorResults[Data->DataTypeIndex] = v;
			}
			check(Data->DataTypeIndex != 0);
		}

		void SetInstance(FCacheAddress Address, const TManagedPtr<const FInstance>& Value)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Instance || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Instance;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = InstanceResults.Num();
				InstanceResults.Add(Value.ToWeakPtr());
			}
			else
			{
				InstanceResults[Data->DataTypeIndex] = Value.ToWeakPtr();
			}

			check(Data->DataTypeIndex != 0);
		}

		void SetExtensionData(FCacheAddress Address, const TManagedPtr<const FExtensionData>& Value)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::ExtensionData || Data->DataType == EDataType::None);
			Data->DataType = EDataType::ExtensionData;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = ExtensionDataResults.Num();
				ExtensionDataResults.Add(Value.ToWeakPtr());
			}
			else
			{
				ExtensionDataResults[Data->DataTypeIndex] = Value.ToWeakPtr();
			}
			check(Data->DataTypeIndex != 0);
		}

		void SetInstancedStruct(FCacheAddress Address, const TManagedPtr<const FInstancedStruct>& Value)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::InstancedStruct || Data->DataType == EDataType::None);
			Data->DataType = EDataType::InstancedStruct;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = InstancedStructResults.Num();
				InstancedStructResults.Add(Value.ToWeakPtr());
			}
			else
			{
				InstancedStructResults[Data->DataTypeIndex] = Value.ToWeakPtr();
			}
			check(Data->DataTypeIndex != 0);
		}
		
		void SetImage(FCacheAddress Address, const TManagedPtr<const FImage>& Value)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Image || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Image;
			Data->IsValueValid = true;

			const TManagedPtr<const FImage>* ValueToStorePtr;
			if (Value.IsValid())
			{
				ValueToStorePtr = &Value;
			}
			else
			{
				// Set to special null reference that is not valid but can be checked if has been set.
				ValueToStorePtr = &StrongImageResults[0];  
			}

			check(ValueToStorePtr->IsSet());

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = ImageResults.Num();
				ImageResults.Emplace(ValueToStorePtr->ToWeakPtr());
				StrongImageResults.Emplace(*ValueToStorePtr);
			}
			else
			{
				ImageResults[Data->DataTypeIndex] = ValueToStorePtr->ToWeakPtr();
				StrongImageResults[Data->DataTypeIndex] = *ValueToStorePtr;
			}
			check(Data->DataTypeIndex != 0);

			UE::Mutable::Private::UpdateLLMStats();
		}

		void SetMesh(FCacheAddress Address, const TManagedPtr<const FMesh>& Value)
		{
			check(Address.At < OpExecutionData.size_code());

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);

			check(Data->DataType == EDataType::Mesh || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Mesh;
			Data->IsValueValid = true;

			const TManagedPtr<const FMesh>* ValueToStorePtr;
			if (Value.IsValid())
			{
				ValueToStorePtr = &Value;
			}
			else
			{
				// Set to special null reference that is not valid but can be check if is Set.
				ValueToStorePtr = &StrongMeshResults[0];   
			}

			check(ValueToStorePtr->IsSet());

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = MeshResults.Num();
				MeshResults.Emplace(ValueToStorePtr->ToWeakPtr());
				StrongMeshResults.Emplace(*ValueToStorePtr);
			}
			else
			{
				MeshResults[Data->DataTypeIndex] = ValueToStorePtr->ToWeakPtr();
				StrongMeshResults[Data->DataTypeIndex] = *ValueToStorePtr;
			}
			check(Data->DataTypeIndex != 0);

			UE::Mutable::Private::UpdateLLMStats();
		}

		void SetSkeletalMesh(FCacheAddress Address, const TManagedPtr<const FSkeletalMesh>& Value)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::SkeletalMesh || Data->DataType == EDataType::None);
			Data->DataType = EDataType::SkeletalMesh;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = SkeletalMeshResults.Num();
				SkeletalMeshResults.Add(Value);
			}
			else
			{
				SkeletalMeshResults[Data->DataTypeIndex] = Value;
			}
			check(Data->DataTypeIndex != 0);

			UE::Mutable::Private::UpdateLLMStats();
		}

		void SetLayout(FCacheAddress Address, const TManagedPtr<const FLayout>& Value)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::Layout || Data->DataType == EDataType::None);
			Data->DataType = EDataType::Layout;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = LayoutResults.Num();
				LayoutResults.Add(Value);
			}
			else
			{
				LayoutResults[Data->DataTypeIndex] = Value;
			}
			check(Data->DataTypeIndex != 0);

			UE::Mutable::Private::UpdateLLMStats();
		}

		void SetString(FCacheAddress Address, const TManagedPtr<const String>& Value)
		{
			check(Address.At < OpExecutionData.size_code());
			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			check(Data->DataType == EDataType::String || Data->DataType == EDataType::None);
			Data->DataType = EDataType::String;
			Data->IsValueValid = true;

			if (!Data->DataTypeIndex)
			{
				Data->DataTypeIndex = StringResults.Num();
				StringResults.Add(Value.ToWeakPtr());
			}
			else
			{
				StringResults[Data->DataTypeIndex] = Value.ToWeakPtr();
			}
			check(Data->DataTypeIndex!=0);
		}


		inline void IncreaseHitCount(FCacheAddress Address)
		{
			// Don't count hits for instruction 0, which is always null. It is usually already
			// check that At is not 0, and then it is not requested, generating a stray non-zero count
			// at its position.
			if (Address.At)
			{
				check(Address.At < OpExecutionData.size_code());
				FOpExecutionData& Data = OpExecutionData[Address];
				Data.OpHitCount++;
			}
		}

		inline void SetForceCached(OP::ADDRESS Address)
		{
			// \TODO: It only locks Address,0,0
			if (Address)
			{
				check(Address < OpExecutionData.size_code());
				FOpExecutionData& Data = OpExecutionData[FCacheAddress(Address, 0, 0)];
				Data.IsCacheLocked = true;
			}
		}

		bool TryAquireCachedResultSet(TConstArrayView<FCacheAddress> AddressSet)
		{
			TArray<TManagedPtr<const FImage>, TInlineAllocator<16>> LocalImages;
			TArray<TManagedPtr<const FMesh> , TInlineAllocator<16>> LocalMeshes;
			TArray<FOpExecutionData*        , TInlineAllocator<16>> LocalData;

			if (AddressSet.IsEmpty())
			{
				return true;
			}

			for (const FCacheAddress& Address : AddressSet)
			{
				if (!Address.At)
				{
					continue;
				}

				check(Address.At < OpExecutionData.size_code());

				FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
			
				if (!Data)
				{
					return false;
				}
			
				if (Address.Type == FScheduledOp::EType::ImageDesc)
				{
					if (!Data->IsDescCacheValid)
					{
						return false;
					}
				}
				else
				{
					switch (Data->DataType)
					{
						case EDataType::Image:
						{
							if (!LocalImages.Add_GetRef(ImageResults[Data->DataTypeIndex].Pin()).IsSet())
							{
								return false;
							}
							LocalData.Add(Data);
							break;
						}
						case EDataType::Mesh:
						{
							if (!LocalMeshes.Add_GetRef(MeshResults[Data->DataTypeIndex].Pin()).IsSet())
							{
								return false;
							}
							LocalData.Add(Data);
							break;
						}

						default:
						{
							if (!Data->IsValueValid)
							{
								return false;
							}
							break;
						}
					}
				}
			}

			// We have been successful acquiring all addresses in the set. 
			// Commit resource acquisition.
			for (int32 Index = LocalData.Num() - 1; Index >= 0; --Index)
			{
				FOpExecutionData* Data = LocalData[Index];

				switch (Data->DataType)
				{
					case EDataType::Image:
					{
						StrongImageResults[Data->DataTypeIndex] = LocalImages[Index];
						break;
					}
					case EDataType::Mesh:
					{
						StrongMeshResults[Data->DataTypeIndex] = LocalMeshes[Index];
						break;
					}

					default:
					{
						check(false);
						break;
					}
				}	
			}

			return true;
		}

		bool AquireCachedResult(FCacheAddress Address)
		{
			if (!Address.At)
			{
				return false;
			}

			check(Address.At < OpExecutionData.size_code());

			FOpExecutionData* Data = OpExecutionData.get_ptr(Address);
		
			if (!Data)
			{
				return false;
			}

			if (Address.Type == FScheduledOp::EType::ImageDesc)
			{
				return Data->IsDescCacheValid;
			}
	
			switch (Data->DataType)
			{
				case EDataType::Image:
				{
					if (StrongImageResults[Data->DataTypeIndex].IsSet())
					{
						return true;
					}
					else
					{
						TManagedPtr<const FImage> PinnedPtr = ImageResults[Data->DataTypeIndex].Pin();
						StrongImageResults[Data->DataTypeIndex] = PinnedPtr;
						return PinnedPtr.IsSet();
					}
				}
				case EDataType::Mesh:
				{
					if (StrongMeshResults[Data->DataTypeIndex].IsSet())
					{
						return true;
					}
					else
					{

						TManagedPtr<const FMesh> PinnedPtr = MeshResults[Data->DataTypeIndex].Pin();
						StrongMeshResults[Data->DataTypeIndex] = PinnedPtr;
						return PinnedPtr.IsSet();
					}
				}

				default:
				{
					return Data->IsValueValid;
				}
			}
		}
	};


	inline bool operator==(const FCacheAddress& a, const FCacheAddress& b)
	{
		return a.At == b.At
			&&
			a.ExecutionIndex == b.ExecutionIndex
			&&
			a.ExecutionOptions == b.ExecutionOptions
			&&
			a.Type == b.Type;
	}

	inline bool operator<(const FCacheAddress& a, const FCacheAddress& b)
	{
		if (a.At < b.At) return true;
		if (a.At > b.At) return false;
		if (a.ExecutionIndex < b.ExecutionIndex) return true;
		if (a.ExecutionIndex > b.ExecutionIndex) return false;
		if (a.ExecutionOptions < b.ExecutionOptions) return true;
		if (a.ExecutionOptions > b.ExecutionOptions) return false;
		return a.Type < b.Type;
	}

	/** Data for an instance that is currently being processed in the mutable system. This means it is
	* between a BeginUpdate and EndUpdate, or during an "atomic" operation (like generate a single resource).
	*/
	struct FLiveInstance
	{
		FInstance::FID InstanceID;
		int32 State = 0;
		uint32 LODMask = 0;
		TManagedPtr<const FInstance> Instance;
		TSharedPtr<const FModel> Model;

		TSharedPtr<const FParameters> OldParameters;
		
		/** Mask of the parameters that have changed since the last update.
		* Every bit represents a state parameter.
		*/
		uint64 UpdatedParameters = 0;

		/** Cached data for the generation of this instance. */
		TSharedPtr<FProgramCache> Cache;

		TSharedPtr<FExternalResourceProvider> ExternalResourceProvider;
		TSharedPtr<FPassthroughObjectLoader> PassthroughObjectLoader;
		
		~FLiveInstance()
		{
			// Manually done to trace mem deallocations
			MUTABLE_CPUPROFILER_SCOPE(LiveInstanceDestructor);
			{
				MUTABLE_CPUPROFILER_SCOPE(LiveInstanceDestructor_DeleteCache);
				Cache = nullptr;
			}

			{	
				MUTABLE_CPUPROFILER_SCOPE(LiveInstanceDestructor_DeleteOldParameters);
				OldParameters = nullptr;
			}
			{
				MUTABLE_CPUPROFILER_SCOPE(LiveInstanceDestructor_DeleteInstance);
				Instance = nullptr;
			}
			{
				MUTABLE_CPUPROFILER_SCOPE(LiveInstanceDestructor_DeleteModel);
				Model = nullptr;
			}
		}
	};


    /** Struct to manage all the memory allocated for resources used during mutable operation. */
    struct FWorkingMemoryManager
    {	
		using MemoryCounter = MemoryCounters::FInternalMemoryCounter;

		template<class Type>
		using TMemoryTrackedArray = TArray<Type, FDefaultMemoryTrackingAllocator<MemoryCounter>>;

		template<class KeyType, class ValueType>
		using TMemoryTrackedMap = TMap<KeyType, ValueType, FDefaultMemoryTrackingSetAllocator<MemoryCounter>>;

		/** Cached traking for streamed model data for one model. */
        struct FModelCacheEntry
        {
            /** Model who's data is being tracked. */
            TWeakPtr<const FModel> Model;

            /** For each model rom, the last time its streamed data was used. */
            TMemoryTrackedArray<TPair<uint64, uint64>> RomWeights;

			/** Count of pending operations for every rom index. */
			TMemoryTrackedArray<uint16> PendingOpsPerRom;
        };

		FLiveInstance CurrentLiveInstance;

		/** Maximum working memory that mutable should be using. */
		int64 BudgetBytes = 0;

		/** Maximum excess memory reached suring the current operation. */
		int64 BudgetExcessBytes = 0;
    	
		/** This value is used to track the order of loading of roms. */
        uint64 RomTick = 0;

		/** Control info for the per-model cache of streamed data. */
        TMemoryTrackedArray<FModelCacheEntry> CachePerModel;

		/** Data for each mutable instance that is being updated. */
		TMemoryTrackedArray<FLiveInstance> LiveInstances;

		/** Temporary reference to the memory of the current instance being updated. Only valid during a mutable "atomic" operation, like a BeginUpdate or a GetImage. */
		TSharedPtr<FProgramCache> CurrentInstanceCache;

    	TSharedPtr<FMeshIdRegistry> CurrentMeshIdRegistry;
    	
		TSharedPtr<FImageIdRegistry> CurrentImageIdRegistry;

    	TSharedPtr<FMaterialIdRegistry> CurrentMaterialIdRegistry;

    	TSharedPtr<FSkeletalMeshIdRegistry> CurrentSkeletalMeshIdRegistry;

    	/** Only valid in initial generation. We can not load UObjects while streaming. */
    	TSharedPtr<FPassthroughObjectLoader> CurrentPassthroughObjectLoader;
    	
		/** Resources that have been used in the past, but haven't been deallocated because they still fitted the memory budget and they could be reused. */
		TMemoryTrackedArray<TSharedPtr<FImage>> PooledImages;

		/** List of intermediate resources that are not soterd anywhere yet. They are still locally referenced by code. */
		TMemoryTrackedArray<TSharedPtr<const FImage>> TempImages;
		TMemoryTrackedArray<TSharedPtr<const FMesh>> TempMeshes;

		/** List of resources that are currently in any cache position, and the number of positions they are in. */
		TMemoryTrackedMap<TSharedPtr<const FResource>, int32> CacheResources;

		/** Given a mutable model, find or create its rom cache. */
		FModelCacheEntry* FindModelCache(const FModel*);
		FModelCacheEntry& FindOrAddModelCache(const TSharedPtr<const FModel>&);

        /** Make sure the working memory is below the internal budget, even counting with the passed additional memory. 
		* An optional function can be passed to "block" the unload of certain roms of data.
		* Return true if it succeeded, false otherwise.
		*/
		bool EnsureBudgetBelow(uint64 AdditionalMemory);
		
		/** Return true if the memory budget is 90% full. */
		bool IsMemoryBudgetFull() const;

		/** Calculate the current usage of memory as used to calculate the budget. */
		int64 GetCurrentMemoryBytes() const;

        /** Register that a specific rom has been requested and update the heuristics to keep it in memory. */
        void MarkRomUsed( int32 RomIndex, const TSharedPtr<const FModel>& );

		/** */
		[[nodiscard]] TManagedPtr<FImage> CreateImage(uint32 SizeX, uint32 SizeY, uint32 Lods, EImageFormat Format, EInitializationType Init)
		{
			CheckRunnerThread();

			uint32 DataSize = FImage::CalculateDataSize(SizeX, SizeY, Lods, Format);

			//TODO: 

			// Make room in the budget
			EnsureBudgetBelow(DataSize);

			// Create it
			TManagedPtr<FImage> Result = MakeManaged<FImage>(SizeX, SizeY, Lods, Format, Init);

			return Result;
		}

		/** Ref will be nulled and relesed in any case. */
		[[nodiscard]] TManagedPtr<FImage> CloneOrTakeOver(TManagedPtr<const FImage>&& Resource)
		{
			CheckRunnerThread();
	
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


		[[nodiscard]] TManagedPtr<FMesh> CreateMesh(int32 BudgetReserveSize)
		{
			CheckRunnerThread();

			EnsureBudgetBelow(BudgetReserveSize);

			TManagedPtr<FMesh> Result = MakeManaged<FMesh>();

			return Result;
		}

		[[nodiscard]] TManagedPtr<FMesh> CloneOrTakeOver(TManagedPtr<const FMesh>&& Resource)
		{
			CheckRunnerThread();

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

		/** */
		[[nodiscard]] TManagedPtr<const FMesh> LoadMesh(const FCacheAddress& From)
		{
			TManagedPtr<const FMesh> Result = CurrentInstanceCache->GetMesh(From);
			return Result;
		}

    	/** */
    	[[nodiscard]] TManagedPtr<const FSkeletalMesh> LoadSkeletalMesh(const FCacheAddress& From)
		{
			TManagedPtr<const FSkeletalMesh> Result = CurrentInstanceCache->GetSkeletalMesh(From);
			return Result;
		}
    	

		/** */
		[[nodiscard]] TManagedPtr<const FImage> LoadImage(const FCacheAddress& From)
		{
			return CurrentInstanceCache->GetImage(From);
		}


    	/** */
    	[[nodiscard]] TManagedPtr<const FMaterial> LoadMaterial(const FCacheAddress& From)
		{
			TManagedPtr<const FMaterial> Result = CurrentInstanceCache->GetMaterial(From);
			return Result;
		}

		/** */
		void StoreImage(const FCacheAddress& To, const TManagedPtr<const FImage>& Resource)
		{
			CurrentInstanceCache->SetImage(To, Resource);
		}

		void StoreMesh(const FCacheAddress& To, const TManagedPtr<const FMesh>& Resource)
		{
			//Resource->CheckIntegrity();
			CurrentInstanceCache->SetMesh(To, Resource);
		}

    	void StoreMaterial(const FCacheAddress& To, const TManagedPtr<const FMaterial>& Resource)
		{
			CurrentInstanceCache->SetMaterial(To, Resource);
		}

		int32 GetRomBytes() const;

		/** Calculate the amount of bytes in data cached in the level 0 and 1 cache in all live instances. */
		int32 GetCacheBytes() const
		{
			int32 Result = 0;
			TSet<TManagedPtr<const FResource>> Cache0Unique;
			TSet<TManagedPtr<const FResource>> Cache1Unique;

			for (const FLiveInstance& Instance : LiveInstances)
			{
			CodeContainer<FProgramCache::FOpExecutionData>::iterator it = Instance.Cache->OpExecutionData.begin();
			for (; it.IsValid(); ++it)
			{
				if (!(*it).DataTypeIndex)
				{
					continue;
				}

				TSet<TManagedPtr<const FResource>>* TargetSet = &Cache0Unique;
				if ((*it).IsCacheLocked)
				{
					TargetSet = &Cache1Unique;
				}

				switch ((*it).DataType)
				{
				case EDataType::Image:
				{
					TManagedPtr<const FImage> Value = Instance.Cache->ImageResults[(*it).DataTypeIndex].Pin();
					if (Value)
					{
						TargetSet->Add(MoveTemp(Value));
					}
					break;
				}
				case EDataType::Mesh:
				{
					TManagedPtr<const FMesh> Value = Instance.Cache->MeshResults[(*it).DataTypeIndex].Pin();
					if (Value)
					{
						TargetSet->Add(MoveTemp(Value));
					}
					break;
				}
				default:
					break;
				}
			}
		}

			// Merge
			Cache0Unique.Append(Cache1Unique);

			// Count
			for (const TManagedPtr<const FResource>& Value : Cache0Unique)
			{
				Result += Value->GetDataSize();
			}

			return Result;
		}

		/** 
		 * Remove all intermediate data (big and small) from the memory except for the one that has been explicitely
		 * marked as state cache.
		 */
		void ClearCacheLayer0()
		{
			check(CurrentInstanceCache);

			MUTABLE_CPUPROFILER_SCOPE(ClearLayer0);

			CodeContainer<FProgramCache::FOpExecutionData>::iterator it = CurrentInstanceCache->OpExecutionData.begin();
			for (; it.IsValid(); ++it)
			{
				FProgramCache::FOpExecutionData& Data = *it;
				if (!Data.DataTypeIndex || Data.IsCacheLocked)
				{
					continue;
				}

				switch (Data.DataType)
				{
				case EDataType::Image:
				{
					CurrentInstanceCache->ImageResults[Data.DataTypeIndex] = nullptr;
					CurrentInstanceCache->StrongImageResults[Data.DataTypeIndex] = nullptr;
					break;
				}

				case EDataType::Mesh:
				{
					CurrentInstanceCache->MeshResults[Data.DataTypeIndex] = nullptr;
					CurrentInstanceCache->StrongMeshResults[Data.DataTypeIndex] = nullptr;
					break;
				}

				case EDataType::SkeletalMesh:
				{
					CurrentInstanceCache->SkeletalMeshResults[Data.DataTypeIndex] = nullptr;
					break;
				}

				case EDataType::Layout:
				{
					CurrentInstanceCache->LayoutResults[Data.DataTypeIndex] = nullptr;
					break;
				}

				case EDataType::Instance:
				{
					CurrentInstanceCache->InstanceResults[Data.DataTypeIndex] = nullptr;
					break;
				}

				default:
					break;
				}

				Data.OpHitCount = 0;
				Data.IsValueValid = false;
			}
		}


		/** Remove all intermediate data (big and small) from the memory including the one that has been explicitely
		* marked as state cache.
		*/
		void ClearCacheLayer1()
		{
			MUTABLE_CPUPROFILER_SCOPE(ClearLayer1);

			CodeContainer<FProgramCache::FOpExecutionData>::iterator it = CurrentInstanceCache->OpExecutionData.begin();
			for (; it.IsValid(); ++it)
			{
				FProgramCache::FOpExecutionData& Data = *it;
				
				Data.OpHitCount = 0;
				Data.IsValueValid = false;
			}

			for (TManagedWeakPtr<const FImage>& Value : CurrentInstanceCache->ImageResults)
			{
				Value = nullptr;
			}

			for (TManagedPtr<const FImage>& Value : CurrentInstanceCache->StrongImageResults)
			{
				Value = nullptr;
			}


			for (TManagedWeakPtr<const FSkeletalMesh>& Value : CurrentInstanceCache->SkeletalMeshResults)
			{
				Value = nullptr;
			}

			for (TManagedPtr<const FMesh>& Value : CurrentInstanceCache->StrongMeshResults)
			{
				Value = nullptr;
			}


			for (TManagedWeakPtr<const FLayout>& Value : CurrentInstanceCache->LayoutResults)
			{
				Value = nullptr;
			}

			for (TManagedWeakPtr<const FInstance>& Value : CurrentInstanceCache->InstanceResults)
			{
				Value = nullptr;
			}
		}


		void LogWorkingMemory(const class CodeRunner* CurrentRunner) const;


#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		static constexpr uint64 InvalidRunnerId = 0;
		std::atomic<uint64> DebugCurrentRunnerId {1};
		
		/** Temp variable with the ID of the thread running code, for debugging. */
		uint32 DebugRunnerThreadID = FThread::InvalidThreadId;
		uint64 DebugRunnerID = InvalidRunnerId;
#endif

		/** This is a development-only check to make sure calls to resource management happen in the correct thread. */
		FORCEINLINE void BeginRunnerThread()
		{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			// If this check fails it means have not set up correctly all the paths to debug threading for resource management.
			check(DebugRunnerThreadID == FThread::InvalidThreadId);
			check(DebugRunnerID == InvalidRunnerId)

			DebugRunnerThreadID = FPlatformTLS::GetCurrentThreadId();
			DebugRunnerID = ++DebugCurrentRunnerId;
#endif
		}

		/** This is a development-only check to make sure calls to resource management happen in the correct thread. */
		FORCEINLINE void ResetRunnerThread()
		{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			// If this check fails it means have not set up correctly all the paths to debug threading for resource management.
			check(DebugRunnerThreadID == FThread::InvalidThreadId);
			check(DebugRunnerID != InvalidRunnerId)

			DebugRunnerThreadID = FPlatformTLS::GetCurrentThreadId();
#endif
		}

		/** This is a development-only check to make sure calls to resource management happen in the correct thread. */
		FORCEINLINE void InvalidateRunnerThread()
		{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			// If this check fails it means have not set up correctly all the paths to debug threading for resource management.
			check(DebugRunnerThreadID != FThread::InvalidThreadId);
			check(DebugRunnerID != InvalidRunnerId)

			DebugRunnerThreadID = FThread::InvalidThreadId;
#endif
		}

		/** This is a development-only check to make sure calls to resource management happen in the correct thread. */
		FORCEINLINE void CheckRunnerThread()
		{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			// If this check fails it means have not set up correctly all the paths to debug threading for resource management.
			check(DebugRunnerThreadID != FThread::InvalidThreadId);
			check(DebugRunnerID != InvalidRunnerId);

			// If this check fails it means we are doing resource management from a thread that is not the CodeRunner::RunCode
			// thread, and this is not allowed.
			check(DebugRunnerThreadID == FPlatformTLS::GetCurrentThreadId());
			check(DebugRunnerID == DebugCurrentRunnerId);
#endif
		}


		/** This is a development-only check to make sure calls to resource management happen in the correct thread. */
		FORCEINLINE void EndRunnerThread()
		{
			CurrentInstanceCache->CheckHitCountsCleared();

			// If this check fails it means some operation is not correctly handling resource management and didn't release
			// a resource it created.
			// This should be reported and reviewed, but it is not fatal. Some unnecessary memory may be used temporarily.
			ensure(TempImages.Num() == 0);
			ensure(TempMeshes.Num() == 0);

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			// If this check fails it means have not set up correctly all the paths to debug threading for resource management.
			check(DebugRunnerThreadID != FThread::InvalidThreadId);
			check(DebugRunnerID != InvalidRunnerId);

			DebugRunnerThreadID = FThread::InvalidThreadId;
			DebugRunnerID = InvalidRunnerId;
#endif
		}

	};
	
	
    /** Main system class to load models and build instances. */
	class FSystem
	{
    public:
        //! This constant can be used in place of the lodMask in methods like BeginUpdate
        static constexpr uint32 AllLODs = 0xffffffff;

		//! Constructor of a system object to build data.
        //! \param Settings Optional class with the settings to use in this system. The default
        //! value configures a production-ready system.
		UE_API FSystem( const FSettings& Settings = FSettings());

        //! Set a new provider for model data. 
        UE_API void SetStreamingInterface(const TSharedPtr<FModelReader>& );

        /** Set the working memory limit, overrding any set in the settings when the system was created.
         * Refer to Settings::SetWorkingMemoryBudget for more information.
		 */
        UE_API void SetWorkingMemoryBytes( uint64 Bytes );

        /** Removes all the possible working memory regardless of the budget set. This may make following 
		* operations take longer.
		*/
		UE_API void ClearWorkingMemory();
		
		/** Set a function that will be used to convert image pixel formats instead of the internal conversion. 
		* \warning The provided function can be called from any thread, and also concurrently.
		* If this function fails (returns false in the first parameter) the internal function is attempted next.
		* This is useful to provide higher-quality external compressors in editor or when cooking.
		*/
		UE_API void SetImagePixelConversionOverride(const FImageOperator::FImagePixelFormatFunc&);

        //! Create a new instance from the given model. The instance can then be configured through
        //! calls to BeginUpdate/EndUpdate.
        //! A call to NewInstance must be paired to a call to ReleasesInstance when the instance is
        //! no longer needed.
        //! \return An identifier that is always bigger than 0.
        UE_API FInstance::FID NewInstance(const TSharedPtr<const FModel>& Model,
        	const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider,
        	const TSharedPtr<FPassthroughObjectLoader>& PassthroughObjectLoader);

		UE_API void ReuseInstance(FInstance::FID InstanceId,
			const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider,
			const TSharedPtr<FPassthroughObjectLoader>& PassthroughObjectLoader);
		
        //! \brief Update an instance with a new parameter set and/or state.
        //!
        //! \warning a call to BeginUpdate must be paired with a call to EndUpdate once the returned
        //! data has been processed.
        //! \param InstanceID The id of the instance to update, as created by a NewInstance call.
        //! \param Params The parameters that customise this instance.
        //! \param StateIndex The index of the state this instance will be set to. The states range
        //! from 0 to Model::GetStateCount-1
        //! \param LodMask Bitmask selecting the levels of detail to build (i-th bit selects i-th lod).
        //! \return the instance data with all the LOD, components, and ids to generate the meshes 
        //! and images. The returned Instance is only valid until the next call to EndUpdate with 
        //! the same instanceID parameter.
		//!
		//! Very fast. Can be called in the Game Thread.
		UE_API TManagedPtr<const FInstance> BeginUpdate_GameThread(FInstance::FID InstanceID,
			const TSharedPtr<const FParameters>& Params,
			const TSharedPtr<FMeshIdRegistry>& InMeshIdRegistry,
			const TSharedPtr<FImageIdRegistry>& InImageIdRegistry,
			const TSharedPtr<FMaterialIdRegistry>& InMaterialIdRegistry,
			const TSharedPtr<FSkeletalMeshIdRegistry>& InSkeletalMeshIdRegistry,
			int32 StateIndex,
			uint32 LodMask);

		/** Potentially expensive. Must be called in the Mutable Thread. */
		UE_API TManagedPtr<const FInstance> BeginUpdate_MutableThread(FInstance::FID InInstanceID,
			const TSharedPtr<const FParameters>& InParams,
			const TSharedPtr<FMeshIdRegistry>& InMeshIdRegistry,
			const TSharedPtr<FImageIdRegistry>& InImageIdRegistry,
			const TSharedPtr<FMaterialIdRegistry>& InMaterialIdRegistry,
			const TSharedPtr<FSkeletalMeshIdRegistry>& InSkeletalMeshIdRegistry,
			int32 InStateIndex,
			uint32 InLodMask);
		
		//! Only valid between BeginUpdate and EndUpdate
		//! Calculate the description of an image, without generating it.
		UE_API UE::Tasks::TTask<FExtendedImageDesc> GetImageDesc(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FImageId& ImageId);

		//! Only valid between BeginUpdate and EndUpdate
		//! \param MipsToSkip Number of mips to skip compared from the full image.
		//! If 0, all mip levels will be generated. If more levels than possible to discard are specified, 
		//! the image will still contain a minimum number of mips specified at model compile time.
		UE_API UE::Tasks::TTask<TManagedPtr<const FImage>> GetImage(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FImageId& ImageId, int32 MipsToSkip = 0);

		//! Only valid between BeginUpdate and EndUpdate
		UE_API UE::Tasks::TTask<TManagedPtr<const FMesh>> GetMesh(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FMeshId& MeshId, EMeshContentFlags MeshContentFilter = EMeshContentFlags::AllFlags);
		
		UE_API UE::Tasks::TTask<TManagedPtr<const FSkeletalMesh>> GetSkeletalMesh(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FSkeletalMeshId& SkeletalMeshId, EMeshContentFlags MeshContentFilter);

		//! Only valid between BeginUpdate and EndUpdate
		//! Calculate the description of an image, without generating it.
		UE_API FExtendedImageDesc GetImageDescInline(FInstance::FID InstanceID, const FImageId& ImageId);

		//! Only valid between BeginUpdate and EndUpdate
		//! \param MipsToSkip Number of mips to skip compared from the full image.
		//! If 0, all mip levels will be generated. If more levels than possible to discard are specified, 
		//! the image will still contain a minimum number of mips specified at model compile time.
		UE_API TManagedPtr<const FImage> GetImageInline(FInstance::FID InstanceID, const FImageId& ImageId, int32 MipsToSkip = 0);

        //! Only valid between BeginUpdate and EndUpdate
		UE_API TManagedPtr<const FMesh> GetMeshInline(FInstance::FID InstanceID, const FMeshId& MeshId, EMeshContentFlags MeshContentFilter = EMeshContentFlags::AllFlags);
		
		UE_API UE::Tasks::TTask<TManagedPtr<const FMaterial>> GetMaterial(UE::Tasks::FTask Prerequisite, FInstance::FID InstanceID, const FMaterialId& MaterialId);
		
        //! Invalidate and free the last Instance data returned by a call to BeginUpdate with
        //! the same instance index. After a call to this method, that Instance cannot be used any
        //! more and its content is undefined.
        //! \param instance The index of the instance whose last data will be invalidated.
        UE_API void EndUpdate(FInstance::FID InstanceID);

        //! Completely destroy an instance. After a call to this method the given instance cannot be
        //! updated any more, and its resources may have been freed.
        //! \param instance The id of the instance to destroy.
        UE_API void ReleaseInstance(FInstance::FID InstanceID);

		//! Calculate the relevancy of every parameter. Some parameters may be unused depending on
		//! the values of other parameters. This is useful to hide irrelevant parameters in
		//! dynamic user interfaces.
        UE_API void GetParameterRelevancy(FInstance::FID InstanceID,
        	const TSharedPtr<const FParameters>& FParameters,
			TArray<uint32>& OutRelevantParameters);

		UE_API static FMeshId GetMeshId(const TSharedPtr<FMeshIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt);
    	
		UE_API static FImageId GetImageId(const TSharedPtr<FImageIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt);

		UE_API static FMaterialId GetMaterialId(const TSharedPtr<FMaterialIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt);

		UE_API static FSkeletalMeshId GetSkeletalMeshId(const TSharedPtr<FSkeletalMeshIdRegistry>& Registry, const TSharedPtr<const FModel>& Model, const FParameters* Params, OP::ADDRESS RootAt);
		
        // Prevent copy, move and assignment.
        FSystem( const FSystem& ) = delete;
		FSystem& operator=( const FSystem& ) = delete;
        FSystem( FSystem&& ) = delete;
        FSystem& operator=( FSystem&& ) = delete;
		
		/** This method can be used to internally prepare for code execution. */
		MUTABLERUNTIME_API void BeginBuild(const TSharedPtr<const FModel>&,
			const TSharedPtr<FMeshIdRegistry>&,
			const TSharedPtr<FImageIdRegistry>&,
			const TSharedPtr<FMaterialIdRegistry>&,
			const TSharedPtr<FSkeletalMeshIdRegistry>&);
    	
		MUTABLERUNTIME_API void EndBuild();

		MUTABLERUNTIME_API bool BuildBool(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS) ;
		MUTABLERUNTIME_API int32 BuildInt(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS) ;
		MUTABLERUNTIME_API float BuildScalar(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS) ;
		MUTABLERUNTIME_API FVector4f BuildColour(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS) ;
		MUTABLERUNTIME_API TManagedPtr<const String> BuildString(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS) ;
		MUTABLERUNTIME_API TManagedPtr<const FImage> BuildImage(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS, int32 MipsToSkip);
		MUTABLERUNTIME_API TManagedPtr<const FMesh> BuildMesh(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS, EMeshContentFlags MeshContentFilter);
		MUTABLERUNTIME_API TManagedPtr<const FInstance> BuildInstance(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS);
		MUTABLERUNTIME_API TManagedPtr<const FLayout> BuildLayout(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS) ;
    	MUTABLERUNTIME_API FProjector BuildProjector(const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider, const TSharedPtr<const FModel>&, const FParameters*, OP::ADDRESS) ;
    	
        FSettings Settings;

        //! Data streaming interface, if any.
		TSharedPtr<FModelReader> StreamInterface;
    	
		/** Counter used to generate unique IDs for every new instance created in the system. */
        FInstance::FID LastInstanceID = 0;

		/** This flag is turned on when a streaming error or similar happens. Results are not usable.
		* This should only happen in-editor.
		*/
		bool bUnrecoverableError = false;

		/** If this is set, it will be tried first instead of the internal formatting function. */
		FImageOperator::FImagePixelFormatFunc ImagePixelFormatOverride;

		FWorkingMemoryManager WorkingMemoryManager;

		/** The pointer returned by this function is only valid for the duration of the current mutable operation. */
		inline FLiveInstance* FindLiveInstance(FInstance::FID);

        bool CheckUpdatedParameters( const FLiveInstance*, const TSharedPtr<const FParameters>&, uint64& OutUpdatedParameters );
		
		void RunCode(
			const TSharedPtr<FExternalResourceProvider>& ExternalResourceProvider,
			const TSharedPtr<const FModel>&,
			const FParameters*,
			OP::ADDRESS,
			uint32 LODs = AllLODs,
			uint8 ExecutionOptions = 0);

		void PrepareCache(const FModel*, int32 State);

		//! Update some mutable core unreal stats.
		void UpdateStats();
	};
}

#undef UE_API
