// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SampleTrack.h"
#include "Rigs/RigHierarchyDefines.h"
#include "SampleTrackContainer.generated.h"

class FSampleTrackContainer;

USTRUCT()
struct CONTROLRIG_API FSampleTrackHost
{
public:
	GENERATED_BODY();

	FSampleTrackHost();
	FSampleTrackHost(const FSampleTrackHost& InOther);
	virtual ~FSampleTrackHost() {}

	FSampleTrackHost& operator =(const FSampleTrackHost& InOther);

	virtual void Reset();
	virtual void Compact();

	/** By always returning false here, we can disable delta serialization */
	virtual bool Identical(const FSampleTrackHost* Other, uint32 PortFlags) const { return false; }

	virtual bool Serialize(FArchive& InArchive);

	const FSampleTrackContainer* GetContainer() const;
	FSampleTrackContainer* GetContainer();

	int32 AddTimeSample(float InAbsoluteTime, float InDeltaTime);
	int32 AddTimeSampleFromDeltaTime(float InDeltaTime);
	int32 GetNumTimes() const;
	FVector2f GetTimeRange() const;
	int32 GetTimeIndex(float InAbsoluteTime, FSampleTrackIndex& InOutTrackIndex) const;
	float GetAbsoluteTime(int32 InTimeIndex, FSampleTrackIndex& InOutTrackIndex) const;
	float GetDeltaTime(int32 InTimeIndex, FSampleTrackIndex& InOutTrackIndex) const;
	float GetAbsoluteTime(int32 InTimeIndex) const;
	int32 GetTimeIndex(float InAbsoluteTime) const;
	float GetDeltaTime(int32 InTimeIndex) const;
	float GetLastAbsoluteTime() const;
	float GetLastDeltaTime() const;

private:

	TUniquePtr<FSampleTrackContainer> Container;
};

template<>
struct TStructOpsTypeTraits<FSampleTrackHost> : public TStructOpsTypeTraitsBase2<FSampleTrackHost>
{
	enum 
	{
		WithSerializer = true, // struct has a Serialize function for serializing its state to an FArchive.
		WithCopy = true, // struct can be copied via its copy assignment operator.
		WithIdentical = true, // struct can be compared via an Identical(const T* Other, uint32 PortFlags) function.
	};
};

class CONTROLRIG_API FSampleTrackContainer : public TSharedFromThis<FSampleTrackContainer>
{
public:
	FSampleTrackContainer();
	~FSampleTrackContainer();

	void Reset();
	void Shrink();
	void Compact(float InTolerance = KINDA_SMALL_NUMBER);
	void Reserve(int32 InNum);
	bool Serialize(FArchive& InArchive);
	void SetForceToUseCompression(bool InForce = true);

	TSharedPtr<FSampleTrackBase> AddTrack(const FName& InName, FSampleTrackBase::ETrackType InTrackType, const UScriptStruct* InScriptStruct = nullptr);
	TSharedPtr<FSampleTrackBase> FindOrAddTrack(const FName& InName, FSampleTrackBase::ETrackType InTrackType, const UScriptStruct* InScriptStruct = nullptr);

	template<typename T>
	TSharedPtr<FSampleTrack<T>> AddTrack(const FName& InName, FSampleTrackBase::ETrackType InTrackType, const UScriptStruct* InScriptStruct = nullptr)
	{
		check(FSampleTrack<T>().GetTrackType() == InTrackType);
		return StaticCastSharedPtr<FSampleTrack<T>>(AddTrack(InName, InTrackType, InScriptStruct));
	}
	
	template<typename T>
	TSharedPtr<FSampleTrack<T>> FindOrAddTrack(const FName& InName, FSampleTrackBase::ETrackType InTrackType, const UScriptStruct* InScriptStruct = nullptr)
	{
		check(FSampleTrack<T>().GetTrackType() == InTrackType);
		return StaticCastSharedPtr<FSampleTrack<T>>(FindOrAddTrack(InName, InTrackType, InScriptStruct));
	}
	
	TSharedPtr<FSampleTrack<bool>> AddBoolTrack(const FName& InName);
	TSharedPtr<FSampleTrack<int32>> AddInt32Track(const FName& InName);
	TSharedPtr<FSampleTrack<uint32>> AddUint32Track(const FName& InName);
	TSharedPtr<FSampleTrack<float>> AddFloatTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FName>> AddNameTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FString>> AddStringTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FVector3f>> AddVectorTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FQuat4f>> AddQuatTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FTransform3f>> AddTransformTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FLinearColor>> AddLinearColorTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FRigElementKey>> AddRigElementKeyTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FRigComponentKey>> AddRigComponentKeyTrack(const FName& InName);
	TSharedPtr<FSampleTrack<FInstancedStruct>> AddStructTrack(const FName& InName, const UScriptStruct* InScriptStruct);
	TSharedPtr<FSampleTrack<TArray<bool>>> AddBoolArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<int32>>> AddInt32ArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<uint32>>> AddUint32ArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<float>>> AddFloatArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FName>>> AddNameArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FString>>> AddStringArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FVector3f>>> AddVectorArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FQuat4f>>> AddQuatArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FTransform3f>>> AddTransformArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FLinearColor>>> AddLinearColorArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FRigElementKey>>> AddRigElementKeyArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FRigComponentKey>>> AddRigComponentKeyArrayTrack(const FName& InName);
	TSharedPtr<FSampleTrack<TArray<FInstancedStruct>>> AddStructArrayTrack(const FName& InName, const UScriptStruct* InScriptStruct);

	int32 NumTracks() const
	{
		return Tracks.Num();
	}

	int32 GetNumTimes() const;
	FVector2f GetTimeRange() const;
	int32 GetTimeIndex(float InAbsoluteTime, FSampleTrackIndex& InOutTrackIndex) const;
	int32 GetTimeIndex(float InAbsoluteTime) const;
	float GetAbsoluteTime(int32 InTimeIndex, FSampleTrackIndex& InOutTrackIndex) const;
	float GetDeltaTime(int32 InTimeIndex, FSampleTrackIndex& InOutTrackIndex) const;
	float GetAbsoluteTime(int32 InTimeIndex) const;
	float GetDeltaTime(int32 InTimeIndex) const;
	float GetLastAbsoluteTime() const;
	float GetLastDeltaTime() const;

	int32 GetTrackIndex(const FName& InName) const;
	TSharedPtr<const FSampleTrackBase> GetTrack(int32 InIndex) const;
	TSharedPtr<FSampleTrackBase> GetTrack(int32 InIndex);
	TSharedPtr<const FSampleTrackBase> FindTrack(const FName& InName) const;
	TSharedPtr<FSampleTrackBase> FindTrack(const FName& InName);
	
	template<typename T>
	TSharedPtr<const FSampleTrack<T>> GetTrack(int32 InIndex) const
	{
		const TSharedPtr<const FSampleTrackBase> Track = GetTrack(InIndex);
#if WITH_EDITOR
		static const FSampleTrack<T> TypeTestTrack;
		check(TypeTestTrack.GetTrackType() == Track->GetTrackType());
#endif
		return StaticCastSharedPtr<const FSampleTrack<T>, const FSampleTrackBase>(Track);
	}

	template<typename T>
	TSharedPtr<FSampleTrack<T>> GetTrack(int32 InIndex)
	{
		const TSharedPtr<FSampleTrackBase> Track = GetTrack(InIndex);
#if WITH_EDITOR
		static const FSampleTrack<T> TypeTestTrack;
		check(TypeTestTrack.GetTrackType() == Track->GetTrackType());
#endif
		return StaticCastSharedPtr<FSampleTrack<T>, FSampleTrackBase>(Track);
	}

	template<typename T>
	TSharedPtr<const FSampleTrack<TArray<T>>> GetArrayTrack(int32 InIndex) const
	{
		return GetTrack<TArray<T>>(InIndex);
	}

	template<typename T>
	TSharedPtr<FSampleTrack<TArray<T>>> GetArrayTrack(int32 InIndex)
	{
		return GetTrack<TArray<T>>(InIndex);
	}

	TSharedPtr<const FSampleTrack<FInstancedStruct>> GetStructTrack(int32 InIndex) const
	{
		return GetTrack<FInstancedStruct>(InIndex);
	}

	TSharedPtr<FSampleTrack<FInstancedStruct>> GetStructTrack(int32 InIndex)
	{
		return GetTrack<FInstancedStruct>(InIndex);
	}

	TSharedPtr<const FSampleTrack<TArray<FInstancedStruct>>> GetStructArrayTrack(int32 InIndex) const
	{
		return GetArrayTrack<FInstancedStruct>(InIndex);
	}

	TSharedPtr<FSampleTrack<TArray<FInstancedStruct>>> GetStructArrayTrack(int32 InIndex)
	{
		return GetArrayTrack<FInstancedStruct>(InIndex);
	}

	template<typename T>
	TSharedPtr<const FSampleTrack<T>> FindTrack(const FName& InName) const
	{
		const int32 Index = GetTrackIndex(InName);
		if(Tracks.IsValidIndex(Index))
		{
			return GetTrack<T>(Index);
		}
		return nullptr;
	}

	template<typename T>
	TSharedPtr<FSampleTrack<T>> FindTrack(const FName& InName)
	{
		const int32 Index = GetTrackIndex(InName);
		if(Tracks.IsValidIndex(Index))
		{
			return GetTrack<T>(Index);
		}
		return nullptr;
	}

	template<typename T>
	TSharedPtr<const FSampleTrack<TArray<T>>> FindArrayTrack(const FName& InName) const
	{
		return FindTrack<TArray<T>>(InName);
	}

	template<typename T>
	TSharedPtr<FSampleTrack<TArray<T>>> FindArrayTrack(const FName& InName)
	{
		return FindTrack<TArray<T>>(InName);
	}

	TSharedPtr<const FSampleTrack<FInstancedStruct>> FindStructTrack(const FName& InName) const
	{
		return FindTrack<FInstancedStruct>(InName);
	}

	TSharedPtr<FSampleTrack<FInstancedStruct>> FindStructTrack(const FName& InName)
	{
		return FindTrack<FInstancedStruct>(InName);
	}

	TSharedPtr<const FSampleTrack<TArray<FInstancedStruct>>> FindStructArrayTrack(const FName& InName) const
	{
		return FindArrayTrack<FInstancedStruct>(InName);
	}

	TSharedPtr<FSampleTrack<TArray<FInstancedStruct>>> FindStructArrayTrack(const FName& InName)
	{
		return FindArrayTrack<FInstancedStruct>(InName);
	}
	
	int32 AddTimeSample(float InAbsoluteTime, float InDeltaTime);
	int32 AddTimeSampleFromDeltaTime(float InDeltaTime);

	// returns true if all tracks are complete / singleton tracks
	// without references and without atlases
	bool IsEditable() const;

	// makes this container editable, essentially the opposite of making it compact
	bool MakeEditable();

private:

	void AddTrack(TSharedPtr<FSampleTrackBase> InTrack, bool bCreateChildTracks = true);
	static TSharedPtr<FSampleTrackBase> MakeTrack(FSampleTrackBase::ETrackType InTrackType);

public:
	
	// removes all tracks with no data in them or nullptr tracks
	void RemoveInvalidTracks(bool bUpdateNameToIndexMap = true);

	// combines tracks that have the exact same data in them
	void RemoveRedundantTracks(bool bUpdateNameToIndexMap = true, float InTolerance = KINDA_SMALL_NUMBER);

	// combines tracks of the same type into a single, longer track and
	// spawns tracks referencing the larger one's sections
	void MergeTypedTracks(bool bUpdateNameToIndexMap = true, float InTolerance = KINDA_SMALL_NUMBER);

	// introduces a memory optimization to all tracks where necessary, by
	// which the value storage is moved to a unique store and an atlas index
	// array is stored (per sample index) to look up the unique value per sample.
	void EnableTrackAtlas(float InTolerance = KINDA_SMALL_NUMBER);

	/**
	 * Analyses the memory footprint of a sample track (just complete values vs time indices + values)
	 * and converts the track back to a complete representation for memory efficiency
	 */
	void ConvertTracksToComplete();

	/**
	 * After a track has been made editable - we can convert it back to sampled to save memory.
	 */
	void ConvertTracksToSampled(float InTolerance = KINDA_SMALL_NUMBER);

private:
	
	/**
	 * Updates referenced and child track indices given a list providing the new index for each track
	 */
	void UpdateTrackIndices(const TArray<int32>& InNewTrackIndices);

	// Updates the name lookup after larger changes within the container
	void UpdateNameToIndexMap();

	TMap<FName, int32> NameToIndex;
	TArray<TSharedPtr<FSampleTrackBase>> Tracks;
	bool bForceToUseCompression;
	mutable FSampleTrackIndex TimeSampleTrackIndex;

	static const FLazyName AbsoluteTimeName;
	static const FLazyName DeltaTimeName;
};
