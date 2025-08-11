// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/EngineBaseTypes.h"
#include "NiagaraCommon.h"
#include "StructUtils/InstancedStruct.h"
#include "NiagaraDataChannelPublic.generated.h"

struct FNiagaraDataChannelPublishRequest;
class FNiagaraWorldManager;
class UNiagaraDataChannelAsset;
class UNiagaraDataChannel;
class UNiagaraDataChannelHandler;
struct FNiagaraDataChannelGameData;
struct FNiagaraDataChannelData;
struct FNiagaraDataChannelLayoutInfo;
using FNiagaraDataChannelGameDataPtr = TSharedPtr<FNiagaraDataChannelGameData>;
using FNiagaraDataChannelDataPtr = TSharedPtr<FNiagaraDataChannelData>;
using FNiagaraDataChannelLayoutInfoPtr = TSharedPtr<FNiagaraDataChannelLayoutInfo>;

USTRUCT(BlueprintType)
struct FNiagaraDataChannelUpdateContext
{
	GENERATED_BODY();

	UPROPERTY(BlueprintReadOnly, Category = "Data Channel")
	TObjectPtr<class UNiagaraDataChannelReader> Reader;

	UPROPERTY(BlueprintReadOnly, Category = "Data Channel")
	int32 FirstNewDataIndex = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Data Channel")
	int32 LastNewDataIndex = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Data Channel")
	int32 NewElementCount = 0;
};

DECLARE_DYNAMIC_DELEGATE_OneParam(FOnNewNiagaraDataChannelPublish, const FNiagaraDataChannelUpdateContext&, NewDataContext);


USTRUCT(BlueprintType)
struct FNiagaraDataChannelVariable : public FNiagaraVariableBase
{
	GENERATED_USTRUCT_BODY()
	
	bool Serialize(FArchive& Ar);

#if WITH_EDITORONLY_DATA
	
	/** Can be used to track renamed data channel variables */
	UPROPERTY(meta=(IgnoreForMemberInitializationTest))
	FGuid Version = FGuid::NewGuid();

	NIAGARA_API static bool IsAllowedType(const FNiagaraTypeDefinition& Type);
#endif
	
	NIAGARA_API static FNiagaraTypeDefinition ToDataChannelType(const FNiagaraTypeDefinition& Type);

};

template<>
struct TStructOpsTypeTraits<FNiagaraDataChannelVariable> : public TStructOpsTypeTraitsBase2<FNiagaraDataChannelVariable>
{
	enum
	{
		WithSerializer = true,
	};
};

/**
Minimal set of types and declares required for external users of Niagara Data Channels.
*/

/**
Legacy search parameters to support legacy code.
*/
USTRUCT(BlueprintType)
struct FNiagaraDataChannelSearchParameters
{
	GENERATED_BODY()

	FNiagaraDataChannelSearchParameters() = default;

	FNiagaraDataChannelSearchParameters(USceneComponent* Owner)
		: OwningComponent(Owner)
		, Location(FVector::ZeroVector)
		, bOverrideLocation(false)
	{
	}

	FNiagaraDataChannelSearchParameters(USceneComponent* Owner, FVector LocationOverride)
		: OwningComponent(Owner)
		, Location(LocationOverride)
		, bOverrideLocation(true)
	{
	}

	FNiagaraDataChannelSearchParameters(FVector InLocation)
		: OwningComponent(nullptr)
		, Location(InLocation)
		, bOverrideLocation(true)
	{
	}

	[[nodiscard]] NIAGARA_API FVector GetLocation()const;
	[[nodiscard]] inline USceneComponent* GetOwner()const { return OwningComponent; }

	/** In cases where there is an owning component such as an object spawning from itself etc, then we pass that component in. Some handlers may only use it's location but others may make use of more data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	TObjectPtr<USceneComponent> OwningComponent = nullptr;

	/** In cases where there is no owning component for data being read or written to a data channel, we simply pass in a location. We can also use this when bOverrideLocaiton is set. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	FVector Location = FVector::ZeroVector;

	/** If true, even if an owning component is set, the data channel should use the Location value rather than the component location. If this is false, the NDC will get any location needed from the owning component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	uint32 bOverrideLocation : 1 = false;
};


/**
Base class for context used when retrieving a specific set of Data Channel Data to read or write.
Many Data Channel types will have multiple internal sets of data and these parameters control which the Channel should return to users for access.
An example of this would be the Islands Data Channel type which will subdivide the world and have a different set of data for each sub division.
It will return to users the correct data for their location based on these parameters.
NDC Types must specify which of these access context types they require.
The base struct contains only data needed for internal systems to function. 
Beyond this you are free to add anything else you need.
Some data can be intended as input to the search/internal routing or data creation. This should be marked with "NDCAccessContextInput".
Other data can be intended as output to store derived or transient state and pass back to the user. This should be marked with "NDCAccessContextOutput".
*/
USTRUCT(BlueprintType, meta=(Hidden))
struct FNDCAccessContextBase
{
	GENERATED_BODY()

public:

	FNDCAccessContextBase() = default;
	[[nodiscard]] explicit FNDCAccessContextBase(USceneComponent* Owner)
		: OwningComponent(Owner)
		, bIsAutoLinkingSystem(false)
	{
	}

	[[nodiscard]] inline USceneComponent* GetOwner()const { return OwningComponent; }

	UPROPERTY(BlueprintReadWrite, Transient, Category = "Input", meta=(NDCAccessContextInput))
	TObjectPtr<USceneComponent> OwningComponent = nullptr;
	
	/** 
	If true, this access is for a Niagara System that wishes to "Auto link" i.e. not do a proper lookup, just use the currently initializing map entry or the spawned component lookup.
	This is used by NDC Data Interfaces in systems spawned by NDCs to make linking back to the originating NDC entry easier.
	*/
	UPROPERTY(transient)
	uint32 bIsAutoLinkingSystem : 1 = false;
};

/** Utility class to wrap a weak pointer to a Niagara Component allowing FNDCAccessContext to hold an array of weak spawned systems. */
USTRUCT(BlueprintType)
struct FNDCSpawnedSystemRef
{
	GENERATED_BODY()
	
	FNDCSpawnedSystemRef() = default;
	[[nodiscard]] FNDCSpawnedSystemRef(UNiagaraComponent* Component);

	UPROPERTY(BlueprintReadWrite, Transient, Category = "Output")
	TWeakObjectPtr<UNiagaraComponent> SpawnedSystem;

	[[nodiscard]] inline UNiagaraComponent* Get()const{ return SpawnedSystem.Get(); }
};

/**
Basic AccessContext type providing a little more utility than the base.
If you require more data than this you can subclass this or replace entirely and subclass FNDCAccessContextBase.
*/
USTRUCT(BlueprintType)
struct FNDCAccessContext : public FNDCAccessContextBase
{
	GENERATED_BODY()

	FNDCAccessContext() = default;
	[[nodiscard]] explicit FNDCAccessContext(USceneComponent* Owner)
		: FNDCAccessContextBase(Owner)
	{
	}

	[[nodiscard]] explicit FNDCAccessContext(USceneComponent* Owner, FVector LocationOverride)
		: FNDCAccessContextBase(Owner)
		, Location(LocationOverride)
		, bOverrideLocation(true)
		, bOverrideSystemToSpawn(false)
	{
	}

	[[nodiscard]] explicit FNDCAccessContext(FVector InLocation)
		: FNDCAccessContextBase(nullptr)
		, Location(InLocation)
		, bOverrideLocation(true)
		, bOverrideSystemToSpawn(false)
	{
	}

	[[nodiscard]] NIAGARA_API FVector GetLocation()const;

	/** In cases where there is no owning component for data being read or written to a data channel, we simply pass in a location. We can also use this when bOverrideLocaiton is set. */
	UPROPERTY(BlueprintReadWrite, Transient, Category = "Input", meta=(NDCAccessContextInput))
	FVector Location = FVector::ZeroVector;

	/** If true, even if an owning component is set, the data channel should use the Location value rather than the component location. If this is false, the NDC will get any location needed from the owning component. */
	UPROPERTY(BlueprintReadWrite, Transient, Category = "Input", meta=(NDCAccessContextInput))
	uint32 bOverrideLocation : 1 = false;

	/** If true, we'll override the system to spawn for this NDC write. If false, we'll use the system defined in the NDC asset, if there is one. */
	UPROPERTY(BlueprintReadWrite, Category = "Input", meta = (InlineEditCondition, NDCAccessContextInput))
	uint32 bOverrideSystemToSpawn : 1 = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Input", meta = (EditCondition="bOverrideSystemToSpawn", NDCAccessContextInput, AllowedClasses = "/Script/Niagara.NiagaraSystem,/Script/Niagara.NiagaraSystemCollection"))
	TObjectPtr<UObject> SystemToSpawn;

	/** The Niagara System spawned in response to this access, if any. Allows callers to set parameters etc on this system. It is not safe to store and use this component reference later. It can be reclaimed by the system at any time. */
	UPROPERTY(BlueprintReadWrite, Transient, Category = "Output", meta = (NDCAccessContextOutput, ShowOnlyInnerProperties))
	TArray<FNDCSpawnedSystemRef> SpawnedSystems;
};

/** Special legacy access context type. Used only to facilitate legacy NDCs to be usable by the new API. */
USTRUCT(BlueprintType)
struct FNDCAccessContextLegacy : public FNDCAccessContextBase
{
	GENERATED_BODY()

	FNDCAccessContextLegacy() = default;
	[[nodiscard]] explicit FNDCAccessContextLegacy(USceneComponent* Owner)
		: FNDCAccessContextBase(Owner)
	{
	}

	[[nodiscard]] explicit FNDCAccessContextLegacy(USceneComponent* Owner, FVector LocationOverride)
		: FNDCAccessContextBase(Owner)
		, Location(LocationOverride)
		, bOverrideLocation(true)
	{
	}

	[[nodiscard]] explicit FNDCAccessContextLegacy(FVector InLocation)
		: FNDCAccessContextBase(nullptr)
		, Location(InLocation)
		, bOverrideLocation(true)
	{
	}

	[[nodiscard]] NIAGARA_API FVector GetLocation()const;

	/** In cases where there is no owning component for data being read or written to a data channel, we simply pass in a location. We can also use this when bOverrideLocaiton is set. */
	UPROPERTY(BlueprintReadWrite, Transient, Category = "Input", meta = (NDCAccessContextInput))
	FVector Location = FVector::ZeroVector;

	/** If true, even if an owning component is set, the data channel should use the Location value rather than the component location. If this is false, the NDC will get any location needed from the owning component. */
	UPROPERTY(BlueprintReadWrite, Transient, Category = "Input", meta = (NDCAccessContextInput))
	uint32 bOverrideLocation : 1 = false;
};

//Describes a NDC Access Context Type.
//Wrapper around a UScriptStruct* that checks for a valid type.
struct TNDCAccessContextType
{
	TNDCAccessContextType() = default;
	[[nodiscard]] explicit TNDCAccessContextType(UScriptStruct* InStruct)
		: AccessContextStruct(InStruct->IsChildOf(FNDCAccessContextBase::StaticStruct()) ? InStruct : nullptr)
	{
		check(AccessContextStruct);
	}

	[[nodiscard]] const UScriptStruct* Get()const { return AccessContextStruct; }

	//Returns the underlying struct as non-const. Only use to inter operate with code that stores structs without constness.
	[[nodiscard]] UScriptStruct* Get_MutableInteropOnly()const { return const_cast<UScriptStruct*>(AccessContextStruct); }

private:
	const UScriptStruct* AccessContextStruct = nullptr;
};

/**
Context object for Niagara and Game code to access a Niagara Data Channel.
Can be customized per Data Channel to provide specific control for each Data Channel type.
Can include input data from accessing code such as a location, game play tags etc that can influence internal data routing/partitions.
Can also include output data allowing the NDC to pass information back to the accessing code.
*/
USTRUCT(BlueprintType)
struct FNDCAccessContextInst
{
	GENERATED_BODY()

	FNDCAccessContextInst() = default;
	[[nodiscard]] FNDCAccessContextInst(TNDCAccessContextType AccessContextType)
	{
		AccessContext.InitializeAs(AccessContextType.Get());
	}

	inline bool Init(TNDCAccessContextType ParamsType)
	{
		AccessContext.InitializeAs(ParamsType.Get());
		return AccessContext.IsValid();
	}
	
	[[nodiscard]] bool operator==(const FNDCAccessContextInst&) const = default;

	inline void Reset()
	{
		AccessContext.Reset();
	}

	[[nodiscard]] inline bool IsValid()const { return AccessContext.IsValid(); }

	template<typename T = FNDCAccessContextBase>
	[[nodiscard]] inline T& GetChecked() { return AccessContext.GetMutable<T>(); }

	template<typename T = FNDCAccessContextBase>
	[[nodiscard]] inline T* Get() { return AccessContext.GetMutablePtr<T>();	}

	[[nodiscard]] inline const UScriptStruct* GetScriptStruct()const { return AccessContext.GetScriptStruct(); }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Access Context", meta = (ShowOnlyInnerProperties, BaseStruct = "/Script/Niagara.NDCAccessContextBase", ExcludeBaseStruct))
	FInstancedStruct AccessContext;
};


USTRUCT()
struct FNiagaraDataChannelGameDataLayout
{
	GENERATED_BODY();

	/** Map of all variables contained in this DataChannel data and the indices into data arrays for game data. */
	UPROPERTY()
	TMap<FNiagaraVariableBase, int32> VariableIndices;

	/** Helpers for converting LWC types into Niagara simulation SWC types. */
	UPROPERTY()
	TArray<FNiagaraLwcStructConverter> LwcConverters;

	void Init(TConstArrayView<FNiagaraDataChannelVariable> Variables);
};


#if WITH_NIAGARA_DEBUGGER

/** Hooks into internal NiagaraDataChannels code for debugging and testing purposes. */
class FNiagaraDataChannelDebugUtilities
{
public: 

	static NIAGARA_API void BeginFrame(FNiagaraWorldManager* WorldMan, float DeltaSeconds);
	static NIAGARA_API void EndFrame(FNiagaraWorldManager* WorldMan, float DeltaSeconds);
	static NIAGARA_API void Tick(FNiagaraWorldManager* WorldMan, float DeltaSeconds, ETickingGroup TickGroup);
	
	static NIAGARA_API UNiagaraDataChannelHandler* FindDataChannelHandler(FNiagaraWorldManager* WorldMan, UNiagaraDataChannel* DataChannel);

	static void LogWrite(const FNiagaraDataChannelPublishRequest& WriteRequest, const UNiagaraDataChannel* DataChannel, const ETickingGroup& TickGroup);
	static void DumpAllWritesToLog();

	static FNiagaraDataChannelDebugUtilities& Get();
	static void TearDown();

private:
	struct FChannelWriteRequest
	{
		TWeakObjectPtr<const UNiagaraDataChannel> Channel;
		TSharedPtr<FNiagaraDataChannelGameData> Data;
		bool bVisibleToGame = false;
		bool bVisibleToCPUSims = false;
		bool bVisibleToGPUSims = false;
		ETickingGroup TickGroup;
		FString DebugSource;
	};
	struct FFrameDebugData
	{
		uint64 FrameNumber;
		TArray<FChannelWriteRequest> WriteRequests;
	};
	
	static FString ToJson(FNiagaraDataChannelGameData* Data);
	static FString TickGroupToString(const ETickingGroup& TickGroup);
	TArray<FFrameDebugData> FrameData;
};


#endif//WITH_NIAGARA_DEBUGGER


/** Buffer containing a single FNiagaraVariable's data at the game level. AoS layout. LWC Types. */
struct FNiagaraDataChannelVariableBuffer
{
	TArray<uint8> Data;
	TArray<uint8> PrevData;
	int32 Size = 0;

	void Init(const FNiagaraVariableBase& Var)
	{
		//Position types are a special case where we have to store an LWC Vector in game level data and convert to a simulation friendly FVector3f as it enters Niagara.
		if (Var.GetType() == FNiagaraTypeDefinition::GetPositionDef())
		{
			Size = FNiagaraTypeHelper::GetVectorDef().GetSize();
		}
		else
		{
			Size = Var.GetSizeInBytes();
		}
	}

	void Empty() 
	{
		PrevData.Empty();
		Data.Empty(); 
	}

	void Reset()
	{
		PrevData.Reset();
		Data.Reset();
	}

	void BeginFrame(bool bKeepPrevious)
	{
		if (bKeepPrevious)
		{
			Swap(Data, PrevData);
		}
		Data.Reset();
	}

	template<typename T>
	bool Write(int32 Index, const T& InData)
	{
		check(sizeof(T) == Size);
		if (Index >= 0 && Index < Num())
		{
			T* Dest = reinterpret_cast<T*>(Data.GetData()) + Index;
			*Dest = InData;

			return true;
		}
		return false;
	}

	template<typename T>
	bool Read(int32 Index, T& OutData, bool bPreviousFrameData)const
	{
		check(sizeof(T) == Size);

		//Should we fallback to previous if we don't have current?
		//bPreviousFrameData |= Data.Num() == 0;

		int32 NumElems = bPreviousFrameData ? PrevNum() : Num();
		if (Index >= 0 && Index < NumElems)
		{
			const uint8* DataPtr = bPreviousFrameData ? PrevData.GetData() : Data.GetData();
			const T* Src = reinterpret_cast<const T*>(DataPtr) + Index;
			OutData = *Src;

			return true;
		}
		OutData = T();
		return false;
	}

	void SetNum(int32 Num)
	{
		Data.SetNumZeroed(Size * Num);
	}

	void Reserve(int32 Num)
	{
		Data.Reserve(Size * Num);
	}

	int32 Num()const { return Data.Num() / Size; }
	int32 PrevNum()const { return PrevData.Num() / Size; }

	int32 GetElementSize()const { return Size; }
};


/** Storage for game level DataChannels generated by BP / C++ */
struct FNiagaraDataChannelGameData : public TSharedFromThis<FNiagaraDataChannelGameData>
{
private:

	/** Per variable storage buffers. */
	TArray<FNiagaraDataChannelVariableBuffer> VariableData;

	int32 NumElements = 0;
	int32 MaxElements = 0;
	int32 PrevNumElements = 0;

	//Keep reference to the layout this data was built with.
	FNiagaraDataChannelLayoutInfoPtr LayoutInfo;

public:
	
	FNiagaraDataChannelGameData(const FNiagaraDataChannelLayoutInfoPtr& InLayoutInfo);
	NIAGARA_API void Init(const FNiagaraDataChannelLayoutInfoPtr& InLayoutInfo);
	NIAGARA_API void Empty();
	NIAGARA_API void Reset();
	NIAGARA_API void BeginFrame();
	NIAGARA_API void SetNum(int32 NewNum);
	NIAGARA_API void Reserve(int32 NewNum);
	int32 Num() const { return NumElements; }
	int32 Max() const { return MaxElements; }
	int32 PrevNum()const { return PrevNumElements; }

	int32 Add(int32 Count=1)
	{
		int32 Ret = NumElements;
		SetNum(Ret + Count);
		return Ret;
	}

	NIAGARA_API FNiagaraDataChannelVariableBuffer* FindVariableBuffer(const FNiagaraVariableBase& Var);

	NIAGARA_API void WriteToDataSet(FNiagaraDataBuffer* DestBuffer, int32 DestStartIdx, FVector3f SimulationLwcTile);

	NIAGARA_API void AppendFromGameData(const FNiagaraDataChannelGameData& GameData);

	NIAGARA_API void AppendFromDataSet(const FNiagaraDataBuffer* SrcBuffer, FVector3f SimulationLwcTile);

	const FNiagaraDataChannelLayoutInfoPtr& GetLayoutInfo()const { return LayoutInfo; }

	const TConstArrayView<FNiagaraDataChannelVariableBuffer> GetVariableBuffers()const { return VariableData; }
	void SetFromSimCache(const FNiagaraVariableBase& SourceVar, TConstArrayView<uint8> Data, int32 Size);

	template<typename T>
	bool Write(int32 VarIndex, int32 Index, const T& InValue)
	{
		if(VariableData.IsValidIndex(VarIndex))
		{
			FNiagaraDataChannelVariableBuffer& VarBuffer = VariableData[VarIndex];
			return VarBuffer.Write<T>(Index, InValue);
		}
		return false;
	}

	template<typename T>
	bool Read(int32 VarIndex, int32 Index, T& OutValue, bool bPreviousFrame)
	{
		if (VariableData.IsValidIndex(VarIndex))
		{
			FNiagaraDataChannelVariableBuffer& VarBuffer = VariableData[VarIndex];
			return VarBuffer.Read<T>(Index, OutValue, bPreviousFrame);
		}
		return false;
	}
};

/** Niagara Data Channels are a system for communication between Niagara Systems and with game code/Blueprint.

Data channel assets define the payload as well as some transfer settings.
Niagara Systems can read from and write to data channels via data interfaces.
Blueprint and C++ code can also read from and write to data channels using its API functions.

 */
UCLASS(BlueprintType, DisplayName = "Niagara Data Channel", MinimalAPI)
class UNiagaraDataChannelAsset : public UObject
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = DataChannel, Instanced)
	TObjectPtr<UNiagaraDataChannel> DataChannel;
	
	#if WITH_EDITORONLY_DATA
	/** When changing data channel types we cache the old channel and attempt to copy over any common properties from one to the other. */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraDataChannel> CachedPreChangeDataChannel;
	#endif

public:

#if WITH_EDITOR
	NIAGARA_API virtual void PreEditChange(class FProperty* PropertyAboutToChange)override;
	NIAGARA_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)override;
#endif

	[[nodiscard]] UNiagaraDataChannel* Get() const { return DataChannel; }
};

/** A reference to a Niagara Data Channel with a pre-typed access context for convenience. */
USTRUCT(BlueprintType)
struct FNiagaraDataChannelReference
{
	GENERATED_BODY()

	[[nodiscard]] inline UNiagaraDataChannelAsset* GetDataChannel()const { return DataChannel; }
	/** Returns the internal access context instance. Can be invalid. */
	[[nodiscard]] NIAGARA_API const FNDCAccessContextInst& GetAccessContext()const;
	/** Returns a usable access context for accessing the referenced NDC. If the internal context is valid it will include it's input data. */
	[[nodiscard]] NIAGARA_API FNDCAccessContextInst& GetUsableAccessContext()const;
	NIAGARA_API void SetDataChannel(UNiagaraDataChannelAsset* InDataChannel);	
	NIAGARA_API void OnValueChanged();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = DataChannel)
	TObjectPtr<UNiagaraDataChannelAsset> DataChannel;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = DataChannel, meta = (EditCondition = "bCustomAccessContext" , ShowOnlyInnerProperties, ShowNDCAccessContextInput))
	mutable FNDCAccessContextInst AccessContext;

	/** If true this reference will provide a custom access context. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = DataChannel, meta = (InlineEditCondition))
	bool bCustomAccessContext = false;

private:

	void InitAccessContext(bool bTransferExisting = true)const;
};