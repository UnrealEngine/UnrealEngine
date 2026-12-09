// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySequencer.h"
#include "Modules/ModuleManager.h"
#include "EntityFrameworkAssetTypes.h"
#include "MovieSceneTracksComponentTypes.h"
#include "TransformEntityComponent.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "SpatialMath/Transform_Deprecated.h"
#include "Misc/DelayedAutoRegister.h"
#include "Logging/LogMacros.h"

#include "Tracks/MovieSceneVectorTrack.h"

#include "UOL/UniversalEntityLocator.h"
#include "UOL/UniversalEntityComponentLocator.h"
#include "IUniversalObjectLocatorModule.h"

DEFINE_LOG_CATEGORY(LogEntitySequencer);

namespace UE::MovieScene
{

ENTITYSEQUENCER_API bool (*GIsEntitySequencerAccessible)() = nullptr;

void ConvertOperationalProperty(const FVTransform& In, FIntermediate3DTransform& Out)
{
	FRotator Rotation = In.Rotation.Quaternion.Rotator();

	Out = FIntermediate3DTransform(
		In.Translation.Forward, In.Translation.Left, In.Translation.Up,
		Rotation.Roll, Rotation.Pitch, Rotation.Yaw,
		In.Scale.Forward, In.Scale.Left, In.Scale.Up
	);
}
void ConvertOperationalProperty(const FIntermediate3DTransform& In, FVTransform& Out)
{
	FVTransform NewTransform = {
		FVVector3{In.T_X, In.T_Y, In.T_Z},
		FVRotation{ FQuat(In.GetRotation()) },
		FVVector3{In.S_X, In.S_Y, In.S_Z}
	};

	Out = NewTransform;
}
void ConvertOperationalProperty(const verse::transform& In, FIntermediate3DTransform& Out)
{
	FRotator Rotation = In.Rotation.Quaternion.Rotator();

	Out = FIntermediate3DTransform(
		In.Translation.X, In.Translation.Y, In.Translation.Z,
		Rotation.Roll, Rotation.Pitch, Rotation.Yaw,
		In.Scale.X, In.Scale.Y, In.Scale.Z
	);
}
void ConvertOperationalProperty(const FIntermediate3DTransform& In, verse::transform& Out)
{
	verse::transform NewTransform = {
		verse::vector3{In.S_X, In.S_Y, In.S_Z},
		verse::rotation{ FQuat(In.GetRotation()) },
		verse::vector3{In.T_X, In.T_Y, In.T_Z}
	};

	Out = NewTransform;
}

void ConvertOperationalProperty(const verse::vector2& In, FDoubleIntermediateVector& Out)
{
	Out.X = In.X;
	Out.Y = In.Y;
}
void ConvertOperationalProperty(const FDoubleIntermediateVector& In, verse::vector2& Out)
{
	Out.X = In.X;
	Out.Y = In.Y;
}
void ConvertOperationalProperty(const verse::vector3& In, FDoubleIntermediateVector& Out)
{
	Out.X = In.X;
	Out.Y = In.Y;
	Out.Z = In.Z;
}
void ConvertOperationalProperty(const FDoubleIntermediateVector& In, verse::vector3& Out)
{
	Out.X = In.X;
	Out.Y = In.Y;
	Out.Z = In.Z;
}
void ConvertOperationalProperty(const FVVector3& In, FDoubleIntermediateVector& Out)
{
	Out.X = In.Left;
	Out.Y = In.Forward;
	Out.Z = In.Up;
}
void ConvertOperationalProperty(const FDoubleIntermediateVector& In, FVVector3& Out)
{
	Out.Left = In.X;
	Out.Forward = In.Y;
	Out.Up = In.Z;
}

void SetTransformComponentTransform(UObject* InObject, const FIntermediate3DTransform& InTransform)
{
	FVTransform NewTransform;
	ConvertOperationalProperty(InTransform, NewTransform);

	CastChecked<verse::transform_component>(InObject)->SetLocalTransform(NewTransform);
}
FIntermediate3DTransform GetTransformComponentTransform(const UObject* InObject)
{
	FVTransform Transform = CastChecked<const verse::transform_component>(InObject)->GetLocalTransform();

	FIntermediate3DTransform Result;
	ConvertOperationalProperty(Transform, Result);
	return Result;
}

void InitializeNewVectorTrack(UMovieSceneTrack* Track, const FProperty* Property)
{
	if (UMovieSceneDoubleVectorTrack* VectorTrack = Cast<UMovieSceneDoubleVectorTrack>(Track))
	{
		const FStructProperty* StructProp = CastField<const FStructProperty>(Property);
		if (StructProp && StructProp->Struct)
		{
			if (StructProp->Struct == StaticStruct<verse::vector2>())
			{
				VectorTrack->SetNumChannelsUsed(2);
			}
			else if (StructProp->Struct == StaticStruct<verse::vector3>())
			{
				VectorTrack->SetNumChannelsUsed(3);
			}
			else if (StructProp->Struct == StaticStruct<FVVector3>())
			{
				VectorTrack->SetNumChannelsUsed(3);
			}
		}
	}
}



template<typename UObjectPropertyType, typename StorageType>
struct TDynamicVerseVariantTraits : TDynamicVariantTraitsBase<StorageType>
{
	using StorageTypeParam = typename TCallTraits<StorageType>::ParamType;

	using InitializeNewTrackPtr   = void(*)(UMovieSceneTrack*, const FProperty*);

	TDynamicVerseVariantTraits()
	{
		this->Struct               = StaticStruct<UObjectPropertyType>();
		this->CastToOperational    = CastToOperationalImpl;
		this->CastToFinal          = CastToFinalImpl;
		this->RetrieveSlowProperty = RetrieveSlowPropertyImpl;
		this->ApplySlowProperty    = ApplySlowPropertyImpl;
	}

	TDynamicVerseVariantTraits<UObjectPropertyType, StorageType>& SetTrackClass(TSubclassOf<UMovieSceneTrack> InTrackClass)
	{
		this->TrackClass = InTrackClass;
		return *this;
	}

	TDynamicVerseVariantTraits<UObjectPropertyType, StorageType>& SetTrackInitializer(InitializeNewTrackPtr InFunc)
	{
		this->InitializeNewTrack = InFunc;
		return *this;
	}

	static void CastToOperationalImpl(const void* In, StorageType& OutValue)
	{
		const UObjectPropertyType* PropertyAddress = static_cast<const UObjectPropertyType*>(In);
		ConvertOperationalProperty(*PropertyAddress, OutValue);
	}
	static void CastToFinalImpl(StorageTypeParam InValue, void* Out)
	{
		UObjectPropertyType* PropertyAddress = static_cast<UObjectPropertyType*>(Out);
		ConvertOperationalProperty(InValue, *PropertyAddress);
	}

	static void RetrieveSlowPropertyImpl(const UObject* InObject, FTrackInstancePropertyBindings* PropertyBindings, StorageType& OutValue)
	{
		UObjectPropertyType Value = PropertyBindings->GetCurrentValue<UObjectPropertyType>(*InObject);
		ConvertOperationalProperty(Value, OutValue);
	}
	static void ApplySlowPropertyImpl(UObject* InObject, FTrackInstancePropertyBindings* PropertyBindings, StorageTypeParam InValue)
	{
		UObjectPropertyType NewValue{};
		ConvertOperationalProperty(InValue, NewValue);

		PropertyBindings->CallFunction<UObjectPropertyType>(*InObject, NewValue);
	}
};


} // namespace UE::MovieScene

class FEntitySequencerModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		using namespace UE::UniversalObjectLocator;

		IUniversalObjectLocatorModule& UolModule = FModuleManager::Get().LoadModuleChecked<IUniversalObjectLocatorModule>("UniversalObjectLocator");
		{
			FFragmentTypeParameters FragmentTypeParams("entity", NSLOCTEXT("EntityLocator", "Entity", "Entity"));
			FragmentTypeParams.PrimaryEditorType = "Entity";
			FUniversalEntityLocator::FragmentType = UolModule.RegisterFragmentType<FUniversalEntityLocator>(FragmentTypeParams);
		}

		{
			FFragmentTypeParameters FragmentTypeParams("entity_component", NSLOCTEXT("EntityComponentLocator", "Component", "Component"));
			FragmentTypeParams.PrimaryEditorType = "EntityComponent";
			FUniversalEntityComponentLocator::FragmentType = UolModule.RegisterFragmentType<FUniversalEntityComponentLocator>(FragmentTypeParams);
		}


		auto RegisterSequencerTypes = []
		{
			using namespace UE::MovieScene;
			FMovieSceneTracksComponentTypes* TracksComponents = FMovieSceneTracksComponentTypes::Get();

			TracksComponents->Accessors.Transform.Add(verse::transform_component::StaticClass(), "__verse_0x272F15E7_LocalTransformInternal", GetTransformComponentTransform, SetTransformComponentTransform);

			// Add transform types
			TracksComponents->Transform.PropertyTraits.AddDynamicType(
				TDynamicVerseVariantTraits<FVTransform, FIntermediate3DTransform>()
			);
			TracksComponents->Transform.PropertyTraits.AddDynamicType(
				TDynamicVerseVariantTraits<verse::transform, FIntermediate3DTransform>()
			);

			// Add vector types
			TracksComponents->DoubleVector.PropertyTraits.AddDynamicType(
				TDynamicVerseVariantTraits<verse::vector2, FDoubleIntermediateVector>()
				.SetTrackInitializer(InitializeNewVectorTrack)
			);
			TracksComponents->DoubleVector.PropertyTraits.AddDynamicType(
				TDynamicVerseVariantTraits<verse::vector3, FDoubleIntermediateVector>()
				.SetTrackInitializer(InitializeNewVectorTrack)
			);
			TracksComponents->DoubleVector.PropertyTraits.AddDynamicType(
				TDynamicVerseVariantTraits<FVVector3, FDoubleIntermediateVector>()
				.SetTrackInitializer(InitializeNewVectorTrack)
			);
		};


		FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase::EndOfEngineInit, RegisterSequencerTypes);
	}

	virtual void ShutdownModule() override
	{

	}
};

IMPLEMENT_MODULE(FEntitySequencerModule, EntitySequencer)
