// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderPrototypeRecipeConverter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Texture2D.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Guid.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderPrototypeRecipe, Log, All);

namespace UE::CharacterEditTools::Tattoo::Tests::PrototypeRecipe
{
	/** The prototype's field names, per object kind (recipe.Layer, surface_stamp.Stamp/Anchor, skin_recipe.*). */
	static const TArray<FString> UVLayerFields = { TEXT("source"), TEXT("id"), TEXT("name"), TEXT("u"), TEXT("v"), TEXT("width"), TEXT("height"),
		TEXT("rotation"), TEXT("opacity"), TEXT("visible"), TEXT("aspect_locked") };
	static const TArray<FString> StampFields = { TEXT("source"), TEXT("anchor"), TEXT("width_cm"), TEXT("height_cm"), TEXT("rotation"), TEXT("depth_cm"),
		TEXT("min_facing"), TEXT("opacity"), TEXT("visible"), TEXT("aspect_locked"), TEXT("id"), TEXT("name"), TEXT("version") };
	static const TArray<FString> AnchorFields = { TEXT("mesh"), TEXT("revision"), TEXT("triangle"), TEXT("barycentric"), TEXT("right"), TEXT("up"),
		TEXT("normal"), TEXT("lod"), TEXT("space"), TEXT("version"), TEXT("handedness") };
	static const TArray<FString> SkinAnchorFields = { TEXT("reference_revision"), TEXT("triangle"), TEXT("barycentric"), TEXT("right"), TEXT("up"),
		TEXT("normal"), TEXT("lod"), TEXT("space"), TEXT("version"), TEXT("handedness") };
	static const TArray<FString> ProfileFields = { TEXT("region"), TEXT("reference"), TEXT("layout_id"), TEXT("layout_revision"), TEXT("uv_mode"), TEXT("uv_channel") };
	static const TArray<FString> ReferenceFields = { TEXT("kind"), TEXT("asset"), TEXT("state_revision"), TEXT("geometry_revision") };

	/** A layer read from the document, before artwork and anchors are resolved. */
	struct FParsedLayer
	{
		FCharacterTattooBuilderLayer Layer;
		FString PrototypeId;
		FString Source;
		/** Stamps: the prototype revision the anchor is bound to (schema 2 anchor.revision, schema 3 anchor.reference_revision). */
		FString AnchorRevision;
	};

	/** First-error reader: every check returns false and records the message. */
	struct FReader
	{
		FString Error;

		bool Fail(const FString& InMessage)
		{
			if (Error.IsEmpty())
			{
				Error = InMessage;
			}
			return false;
		}

		/** Unknown keys rejected (kwargs / exact key sets), required keys present. */
		bool CheckKeys(const FJsonObject& InObject, const TArray<FString>& InAllowed, const TArray<FString>& InRequired, const FString& InWhat)
		{
			for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : InObject.Values)
			{
				const FString Key(Pair.Key.ToView());
				if (!InAllowed.Contains(Key))
				{
					return Fail(FString::Printf(TEXT("Unknown field '%s' in %s."), *Key, *InWhat));
				}
			}
			for (const FString& Key : InRequired)
			{
				if (!InObject.HasField(Key))
				{
					return Fail(FString::Printf(TEXT("Missing field '%s' in %s."), *Key, *InWhat));
				}
			}
			return true;
		}

		/** A finite JSON number (bool is not a number). Missing: InDefault. */
		bool Number(const FJsonObject& InObject, const TCHAR* InKey, double InDefault, double& OutValue, const FString& InWhat)
		{
			const TSharedPtr<FJsonValue> Value = InObject.TryGetField(InKey);
			if (!Value)
			{
				OutValue = InDefault;
				return true;
			}
			if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Value->AsNumber()))
			{
				return Fail(FString::Printf(TEXT("%s: %s must be finite."), *InWhat, InKey));
			}
			OutValue = Value->AsNumber();
			return true;
		}

		/** An integral JSON number in int32 range (Python: type is int; bool rejected). */
		bool Integer(const FJsonObject& InObject, const TCHAR* InKey, int32 InDefault, bool bInRequired, int32& OutValue, const FString& InWhat)
		{
			const TSharedPtr<FJsonValue> Value = InObject.TryGetField(InKey);
			if (!Value)
			{
				if (bInRequired)
				{
					return Fail(FString::Printf(TEXT("Missing field '%s' in %s."), InKey, *InWhat));
				}
				OutValue = InDefault;
				return true;
			}
			const double Number = Value.IsValid() && Value->Type == EJson::Number ? Value->AsNumber() : 0.5;
			if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Number) || FMath::Frac(Number) != 0.0
				|| Number < static_cast<double>(MIN_int32) || Number > static_cast<double>(MAX_int32))
			{
				return Fail(FString::Printf(TEXT("%s: %s must be an integer."), *InWhat, InKey));
			}
			OutValue = static_cast<int32>(Number);
			return true;
		}

		bool Bool(const FJsonObject& InObject, const TCHAR* InKey, bool bInDefault, bool& bOutValue, const FString& InWhat)
		{
			const TSharedPtr<FJsonValue> Value = InObject.TryGetField(InKey);
			if (!Value)
			{
				bOutValue = bInDefault;
				return true;
			}
			if (!Value.IsValid() || Value->Type != EJson::Boolean)
			{
				return Fail(FString::Printf(TEXT("%s: %s must be a boolean."), *InWhat, InKey));
			}
			bOutValue = Value->AsBool();
			return true;
		}

		/** A JSON string. Missing: InDefault, or an error when required. */
		bool String(const FJsonObject& InObject, const TCHAR* InKey, const FString& InDefault, bool bInRequired, FString& OutValue, const FString& InWhat)
		{
			const TSharedPtr<FJsonValue> Value = InObject.TryGetField(InKey);
			if (!Value)
			{
				if (bInRequired)
				{
					return Fail(FString::Printf(TEXT("Missing field '%s' in %s."), InKey, *InWhat));
				}
				OutValue = InDefault;
				return true;
			}
			if (!Value.IsValid() || Value->Type != EJson::String)
			{
				return Fail(FString::Printf(TEXT("%s: %s must be text."), *InWhat, InKey));
			}
			OutValue = Value->AsString();
			return true;
		}

		/** A list of InCount finite numbers (surface_stamp._vector). */
		bool Vector3(const FJsonObject& InObject, const TCHAR* InKey, FVector& OutValue, const FString& InWhat)
		{
			const TSharedPtr<FJsonValue> Value = InObject.TryGetField(InKey);
			if (!Value)
			{
				return Fail(FString::Printf(TEXT("Missing field '%s' in %s."), InKey, *InWhat));
			}
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			if (!Value.IsValid() || !Value->TryGetArray(Items) || Value->Type != EJson::Array || Items->Num() != 3)
			{
				return Fail(FString::Printf(TEXT("%s: %s must be a list of 3 finite numbers."), *InWhat, InKey));
			}
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const TSharedPtr<FJsonValue>& Item = (*Items)[Index];
				if (!Item.IsValid() || Item->Type != EJson::Number || !FMath::IsFinite(Item->AsNumber()))
				{
					return Fail(FString::Printf(TEXT("%s: %s must be a list of 3 finite numbers."), *InWhat, InKey));
				}
				OutValue[Index] = Item->AsNumber();
			}
			return true;
		}

		/** A JSON object field. */
		bool Object(const FJsonObject& InObject, const TCHAR* InKey, TSharedPtr<FJsonObject>& OutObject, const FString& InWhat)
		{
			const TSharedPtr<FJsonValue> Value = InObject.TryGetField(InKey);
			if (!Value)
			{
				return Fail(FString::Printf(TEXT("Missing field '%s' in %s."), InKey, *InWhat));
			}
			if (!Value.IsValid() || Value->Type != EJson::Object || !Value->AsObject().IsValid())
			{
				return Fail(FString::Printf(TEXT("%s: %s must be an object."), *InWhat, InKey));
			}
			OutObject = Value->AsObject();
			return true;
		}

		/** A JSON list field; missing = empty when not required. */
		bool List(const FJsonObject& InObject, const TCHAR* InKey, bool bInRequired, TArray<TSharedPtr<FJsonValue>>& OutItems, const FString& InWhat)
		{
			const TSharedPtr<FJsonValue> Value = InObject.TryGetField(InKey);
			if (!Value)
			{
				if (bInRequired)
				{
					return Fail(FString::Printf(TEXT("Missing field '%s' in %s."), InKey, *InWhat));
				}
				OutItems.Reset();
				return true;
			}
			if (!Value.IsValid() || Value->Type != EJson::Array)
			{
				return Fail(FString::Printf(TEXT("%s: %s must be a list."), *InWhat, InKey));
			}
			OutItems = Value->AsArray();
			return true;
		}
	};

	static bool IsRevision(const FString& InValue)
	{
		if (InValue.Len() != 64)
		{
			return false;
		}
		for (const TCHAR Char : InValue)
		{
			if (!((Char >= TEXT('0') && Char <= TEXT('9')) || (Char >= TEXT('a') && Char <= TEXT('f'))))
			{
				return false;
			}
		}
		return true;
	}

	/** skin_recipe.SkinReference.validate: starts with '/', no whitespace or ':', not a transient/generated root. */
	static bool IsDurablePath(const FString& InPath)
	{
		if (!InPath.StartsWith(TEXT("/"), ESearchCase::CaseSensitive) || InPath.Contains(TEXT(":"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		for (const TCHAR Char : InPath)
		{
			if (FChar::IsWhitespace(Char))
			{
				return false;
			}
		}
		for (const TCHAR* Prefix : { TEXT("/Engine/Transient"), TEXT("/Temp/"), TEXT("/TattooBuilder/"), TEXT("/Script/") })
		{
			if (InPath.StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
		return true;
	}

	/** Python json.dumps string (ensure_ascii): quotes, backslash and control characters escaped, non-ASCII as \uXXXX (UTF-16 units). */
	static void AppendPythonJsonString(FString& InOutText, const FString& InValue)
	{
		InOutText += TEXT('"');
		for (const TCHAR Char : InValue)
		{
			switch (Char)
			{
			case TEXT('"'):
				InOutText += TEXT("\\\"");
				break;
			case TEXT('\\'):
				InOutText += TEXT("\\\\");
				break;
			case TEXT('\n'):
				InOutText += TEXT("\\n");
				break;
			case TEXT('\r'):
				InOutText += TEXT("\\r");
				break;
			case TEXT('\t'):
				InOutText += TEXT("\\t");
				break;
			case TEXT('\b'):
				InOutText += TEXT("\\b");
				break;
			case TEXT('\f'):
				InOutText += TEXT("\\f");
				break;
			default:
				if (Char < 0x20 || Char > 0x7e)
				{
					const uint32 Code = static_cast<uint32>(Char);
					if (Code > 0xFFFF)
					{
						const uint32 Offset = Code - 0x10000;
						InOutText += FString::Printf(TEXT("\\u%04x\\u%04x"), 0xD800 + (Offset >> 10), 0xDC00 + (Offset & 0x3FF));
					}
					else
					{
						InOutText += FString::Printf(TEXT("\\u%04x"), Code);
					}
				}
				else
				{
					InOutText += Char;
				}
				break;
			}
		}
		InOutText += TEXT('"');
	}

	static FString Sha256Hex(const FString& InText)
	{
		const FTCHARToUTF8 Utf8(*InText);
		FSHA256Signature Signature;
		FPlatformMisc::GetSHA256Signature(Utf8.Get(), static_cast<uint32>(Utf8.Length()), Signature);
		return Signature.ToString().ToLower();
	}

	/** recipe.Layer fields shared by every schema (validate(): source path, id, finite numbers, positive size, opacity, booleans). */
	static bool ReadUVLayer(FReader& InOutReader, const FJsonObject& InObject, int32 InSchema, FName InSurface, FParsedLayer& OutLayer, const FString& InWhat)
	{
		FCharacterTattooBuilderLayer& Layer = OutLayer.Layer;
		Layer.Kind = ECharacterTattooBuilderLayerKind::UV;
		Layer.UV.Surface = InSurface;

		if (!InOutReader.String(InObject, TEXT("source"), FString(), true, OutLayer.Source, InWhat))
		{
			return false;
		}
		if (!OutLayer.Source.StartsWith(TEXT("/"), ESearchCase::CaseSensitive))
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Artwork must be an Unreal asset path (%s)."), *InWhat, *OutLayer.Source));
		}
		if (!InOutReader.String(InObject, TEXT("id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower), false, OutLayer.PrototypeId, InWhat))
		{
			return false;
		}
		if (OutLayer.PrototypeId.IsEmpty())
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Each layer needs a stable ID."), *InWhat));
		}

		// Schema 1 does not validate the name (any JSON scalar is kept as text); schemas 2 and 3 require text.
		Layer.Name = TEXT("Tattoo");
		if (const TSharedPtr<FJsonValue> Name = InObject.TryGetField(TEXT("name")))
		{
			FString Text;
			if (Name->Type != EJson::String && (InSchema > 1 || !Name->TryGetString(Text)))
			{
				return InOutReader.Fail(FString::Printf(TEXT("%s: Layer name must be text."), *InWhat));
			}
			Layer.Name = Name->Type == EJson::String ? Name->AsString() : Text;
		}

		double U, V, Width, Height, Rotation, Opacity;
		if (!InOutReader.Number(InObject, TEXT("u"), 0.5, U, InWhat) || !InOutReader.Number(InObject, TEXT("v"), 0.5, V, InWhat)
			|| !InOutReader.Number(InObject, TEXT("width"), 1.0, Width, InWhat) || !InOutReader.Number(InObject, TEXT("height"), 1.0, Height, InWhat)
			|| !InOutReader.Number(InObject, TEXT("rotation"), 0.0, Rotation, InWhat) || !InOutReader.Number(InObject, TEXT("opacity"), 1.0, Opacity, InWhat))
		{
			return false;
		}
		if (Width <= 0.0 || Height <= 0.0)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Layer dimensions must be positive."), *InWhat));
		}
		if (Opacity < 0.0 || Opacity > 1.0)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Opacity must be between zero and one."), *InWhat));
		}
		if (!InOutReader.Bool(InObject, TEXT("visible"), true, Layer.bVisible, InWhat) || !InOutReader.Bool(InObject, TEXT("aspect_locked"), true, Layer.bAspectLocked, InWhat))
		{
			return false;
		}
		Layer.UV.Center = FVector2D(U, V);
		Layer.UV.Size = FVector2D(Width, Height);
		Layer.UV.RotationDegrees = static_cast<float>(Rotation);
		Layer.Opacity = static_cast<float>(Opacity);
		return true;
	}

	/** surface_stamp.Anchor / skin_recipe.SkinAnchor frame rules (barycentric range/sum, orthonormal frame matching handedness, lod 0, space, version). */
	static bool ReadAnchorFrame(FReader& InOutReader, const FJsonObject& InAnchor, FCharacterTattooBuilderSurfaceAnchor& OutAnchor, const FString& InWhat)
	{
		int32 Version = 2;
		int32 Handedness = 1;
		int32 Lod = 0;
		if (!InOutReader.Integer(InAnchor, TEXT("version"), 2, false, Version, InWhat) || (Version != 1 && Version != 2))
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Unsupported surface anchor version."), *InWhat));
		}
		if (!InOutReader.Integer(InAnchor, TEXT("handedness"), 1, false, Handedness, InWhat) || (Handedness != 1 && Handedness != -1) || (Version == 1 && Handedness != 1))
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Invalid surface anchor handedness."), *InWhat));
		}
		if (!InOutReader.Integer(InAnchor, TEXT("triangle"), 0, true, OutAnchor.Triangle, InWhat) || OutAnchor.Triangle < 0)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Unsupported surface anchor triangle."), *InWhat));
		}
		if (!InOutReader.Integer(InAnchor, TEXT("lod"), 0, false, Lod, InWhat) || Lod != 0)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Unsupported surface anchor LOD."), *InWhat));
		}
		FString Space;
		if (!InOutReader.String(InAnchor, TEXT("space"), TEXT("reference_cm"), false, Space, InWhat) || Space != TEXT("reference_cm"))
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Unsupported surface anchor coordinate space."), *InWhat));
		}

		FVector Barycentric;
		if (!InOutReader.Vector3(InAnchor, TEXT("barycentric"), Barycentric, InWhat))
		{
			return false;
		}
		if (Barycentric.GetMin() < -1.e-6 || Barycentric.GetMax() > 1.000001 || FMath::Abs(Barycentric.X + Barycentric.Y + Barycentric.Z - 1.0) > 1.e-5)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Invalid surface anchor barycentrics."), *InWhat));
		}
		FVector Axes[3];
		if (!InOutReader.Vector3(InAnchor, TEXT("right"), Axes[0], InWhat) || !InOutReader.Vector3(InAnchor, TEXT("up"), Axes[1], InWhat)
			|| !InOutReader.Vector3(InAnchor, TEXT("normal"), Axes[2], InWhat))
		{
			return false;
		}
		for (const FVector& Axis : Axes)
		{
			if (FMath::Abs(FVector::DotProduct(Axis, Axis) - 1.0) > 1.e-5)
			{
				return InOutReader.Fail(FString::Printf(TEXT("%s: Invalid surface anchor orientation (axes must be unit vectors)."), *InWhat));
			}
		}
		const bool bOrthogonal = FMath::Abs(FVector::DotProduct(Axes[0], Axes[1])) <= 1.e-5 && FMath::Abs(FVector::DotProduct(Axes[0], Axes[2])) <= 1.e-5
			&& FMath::Abs(FVector::DotProduct(Axes[1], Axes[2])) <= 1.e-5;
		// Python _cross: (a1 b2 - a2 b1, a2 b0 - a0 b2, a0 b1 - a1 b0), the same as FVector::CrossProduct on the raw components.
		if (!bOrthogonal || Handedness * FVector::DotProduct(FVector::CrossProduct(Axes[0], Axes[1]), Axes[2]) < 0.99999)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Surface anchor orientation must match its handedness and be orthonormal."), *InWhat));
		}
		OutAnchor.Barycentric = Barycentric;
		OutAnchor.Right = Axes[0];
		OutAnchor.Up = Axes[1];
		OutAnchor.Normal = Axes[2];
		return true;
	}

	/** surface_stamp.Stamp / skin_recipe.SkinStamp shared fields (version 1, cm limits, facing, opacity, booleans, id, name). */
	static bool ReadStampFields(FReader& InOutReader, const FJsonObject& InObject, FParsedLayer& OutLayer, const FString& InWhat)
	{
		FCharacterTattooBuilderLayer& Layer = OutLayer.Layer;
		Layer.Kind = ECharacterTattooBuilderLayerKind::Stamp;
		int32 Version = 1;
		if (!InOutReader.Integer(InObject, TEXT("version"), 1, false, Version, InWhat) || Version != 1)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Unsupported surface stamp version."), *InWhat));
		}
		if (!InOutReader.String(InObject, TEXT("source"), FString(), true, OutLayer.Source, InWhat)
			|| !InOutReader.String(InObject, TEXT("id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower), false, OutLayer.PrototypeId, InWhat)
			|| !InOutReader.String(InObject, TEXT("name"), TEXT("Surface tattoo"), false, Layer.Name, InWhat))
		{
			return false;
		}
		if (!OutLayer.Source.StartsWith(TEXT("/"), ESearchCase::CaseSensitive) || OutLayer.PrototypeId.IsEmpty())
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Surface stamp requires artwork, an ID and a name."), *InWhat));
		}
		double Width, Height, Rotation, Depth, MinFacing, Opacity;
		if (!InOutReader.Number(InObject, TEXT("width_cm"), 12.0, Width, InWhat) || !InOutReader.Number(InObject, TEXT("height_cm"), 12.0, Height, InWhat)
			|| !InOutReader.Number(InObject, TEXT("rotation"), 0.0, Rotation, InWhat) || !InOutReader.Number(InObject, TEXT("depth_cm"), 4.0, Depth, InWhat)
			|| !InOutReader.Number(InObject, TEXT("min_facing"), 0.25, MinFacing, InWhat) || !InOutReader.Number(InObject, TEXT("opacity"), 1.0, Opacity, InWhat))
		{
			return false;
		}
		if (Width < 0.1 || Width > 60.0 || Height < 0.1 || Height > 60.0 || Depth < 0.1 || Depth > 20.0)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Stamp dimensions/depth exceed supported centimetre limits."), *InWhat));
		}
		if (MinFacing < 0.1 || MinFacing > 0.9 || Opacity < 0.0 || Opacity > 1.0)
		{
			return InOutReader.Fail(FString::Printf(TEXT("%s: Invalid stamp facing limit or opacity."), *InWhat));
		}
		if (!InOutReader.Bool(InObject, TEXT("visible"), true, Layer.bVisible, InWhat) || !InOutReader.Bool(InObject, TEXT("aspect_locked"), true, Layer.bAspectLocked, InWhat))
		{
			return false;
		}
		Layer.Stamp.SizeCm = FVector2D(Width, Height);
		Layer.Stamp.RotationDegrees = static_cast<float>(Rotation);
		Layer.Stamp.DepthCm = static_cast<float>(Depth);
		Layer.Stamp.MinFacing = static_cast<float>(MinFacing);
		Layer.Opacity = static_cast<float>(Opacity);
		return true;
	}

	/** layout_id / reference_revision against the body surface data (prototype reference.validate_recipe "Recipe reference does not match"). */
	static bool CheckBodyLayout(FReader& InOutReader, const FPrototypeRecipeContext& InContext, const FString& InLayoutId, const FString& InRevision, const FString& InWhat)
	{
		const UCharacterTattooBuilderSurfaceData* Data = InContext.BodySurfaceData;
		if (!Data)
		{
			return true;
		}
		// Older assets have no LayoutRevision yet; their Revision is the canonical corner digest (= LayoutRevision on the canonical body).
		const FString& LayoutRevision = Data->LayoutRevision.IsEmpty() ? Data->Revision : Data->LayoutRevision;
		if (InLayoutId != Data->LayoutId.ToString() || InRevision != LayoutRevision)
		{
			return InOutReader.Fail(FString::Printf(TEXT("Recipe reference does not match the current rendered body: %s is %s / %s, the body surface data is %s / %s."),
				*InWhat, *InLayoutId, *InRevision, *Data->LayoutId.ToString(), *LayoutRevision));
		}
		return true;
	}

	/** Ids, artwork and anchors: the parsed layers become the state (fails on a missing artwork or an unmapped anchor revision). */
	static bool Finish(FReader& InOutReader, TArray<FParsedLayer>& InOutLayers, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState)
	{
		TSet<FString> Ids;
		for (const FParsedLayer& Parsed : InOutLayers)
		{
			if (Ids.Contains(Parsed.PrototypeId))
			{
				return InOutReader.Fail(FString::Printf(TEXT("Duplicate layer ID: %s"), *Parsed.PrototypeId));
			}
			Ids.Add(Parsed.PrototypeId);
		}

		FCharacterTattooBuilderState State;
		for (FParsedLayer& Parsed : InOutLayers)
		{
			FCharacterTattooBuilderLayer& Layer = Parsed.Layer;
			if (!FGuid::ParseExact(Parsed.PrototypeId, EGuidFormats::DigitsWithHyphens, Layer.Id))
			{
				Layer.Id = FGuid::NewGuid();
				UE_LOGF(LogCharacterTattooBuilderPrototypeRecipe, Log, "Prototype layer id '%ls' is not a UUID; layer '%ls' gets the new Id %ls.",
					*Parsed.PrototypeId, *Layer.Name, *Layer.Id.ToString(EGuidFormats::DigitsWithHyphens));
			}

			UTexture2D* Artwork = InContext.LoadArtwork ? InContext.LoadArtwork(Parsed.Source) : LoadObject<UTexture2D>(nullptr, *Parsed.Source, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Artwork)
			{
				return InOutReader.Fail(FString::Printf(TEXT("Layer '%s' (%s): artwork %s could not be loaded."), *Layer.Name, *Parsed.PrototypeId, *Parsed.Source));
			}
			Layer.Artwork = Artwork;

			if (Layer.Kind == ECharacterTattooBuilderLayerKind::Stamp)
			{
				const FString* Revision = InContext.AnchorRevisionMap.Find(Parsed.AnchorRevision);
				if (!Revision)
				{
					return InOutReader.Fail(FString::Printf(TEXT("Stamp anchor revision %s has no native surface data"), *Parsed.AnchorRevision));
				}
				Layer.Stamp.Anchor.SurfaceRevision = *Revision;
			}
			State.Layers.Add(MoveTemp(Layer));
		}
		OutState = MoveTemp(State);
		return true;
	}

	static bool Done(const FReader& InReader, FText& OutError)
	{
		OutError = FText::FromString(InReader.Error);
		return InReader.Error.IsEmpty();
	}
}

namespace UE::CharacterEditTools::Tattoo::Tests
{
	bool FPrototypeRecipeConverter::Convert(const FString& InJson, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError)
	{
		TSharedPtr<FJsonValue> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InJson), Root) || !Root.IsValid())
		{
			OutError = FText::FromString(TEXT("The tattoo document is not valid JSON."));
			return false;
		}
		// document.read: a dict whose "schema" is an int (bool and text rejected), then 1, 2 or 3.
		const TSharedPtr<FJsonObject> Object = Root->Type == EJson::Object ? Root->AsObject() : nullptr;
		const TSharedPtr<FJsonValue> Schema = Object.IsValid() ? Object->TryGetField(TEXT("schema")) : nullptr;
		if (!Object.IsValid() || !Schema.IsValid() || Schema->Type != EJson::Number || FMath::Frac(Schema->AsNumber()) != 0.0)
		{
			OutError = FText::FromString(TEXT("A versioned tattoo document is required"));
			return false;
		}
		const double Version = Schema->AsNumber();
		if (Version == 1.0)
		{
			return ConvertSchema1(Object.ToSharedRef(), InContext, OutState, OutError);
		}
		if (Version == 2.0)
		{
			return ConvertSchema2(Object.ToSharedRef(), InContext, OutState, OutError);
		}
		if (Version == 3.0)
		{
			return ConvertSchema3(Object.ToSharedRef(), InContext, OutState, OutError);
		}
		OutError = FText::FromString(TEXT("Unsupported tattoo document version"));
		return false;
	}

	bool FPrototypeRecipeConverter::ConvertSchema1(const TSharedRef<FJsonObject>& InObject, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError)
	{
		using namespace PrototypeRecipe;
		FReader Reader;
		const FString What = TEXT("schema 1 recipe");
		// Recipe.from_json passes the keys as kwargs: unknown keys are refused, layout_id and reference_revision are required.
		int32 Schema = 0;
		FString LayoutId;
		FString Revision;
		TArray<TSharedPtr<FJsonValue>> Items;
		if (!Reader.CheckKeys(*InObject, { TEXT("schema"), TEXT("layout_id"), TEXT("reference_revision"), TEXT("layers") }, { TEXT("layout_id"), TEXT("reference_revision") }, What)
			|| !Reader.Integer(*InObject, TEXT("schema"), 1, false, Schema, What)
			|| !Reader.String(*InObject, TEXT("layout_id"), FString(), true, LayoutId, What)
			|| !Reader.String(*InObject, TEXT("reference_revision"), FString(), true, Revision, What)
			|| !Reader.List(*InObject, TEXT("layers"), false, Items, What))
		{
			return Done(Reader, OutError);
		}
		if (Schema != 1)
		{
			Reader.Fail(TEXT("Unsupported native tattoo recipe schema"));
			return Done(Reader, OutError);
		}
		if (LayoutId.IsEmpty() || Revision.IsEmpty())
		{
			Reader.Fail(TEXT("A layout and reference revision are required"));
			return Done(Reader, OutError);
		}

		TArray<FParsedLayer> Layers;
		for (int32 Index = 0; Index < Items.Num(); ++Index)
		{
			const FString LayerWhat = FString::Printf(TEXT("layer %d"), Index);
			const TSharedPtr<FJsonObject> Item = Items[Index].IsValid() && Items[Index]->Type == EJson::Object ? Items[Index]->AsObject() : nullptr;
			if (!Item.IsValid())
			{
				Reader.Fail(FString::Printf(TEXT("%s must be an object."), *LayerWhat));
				return Done(Reader, OutError);
			}
			FParsedLayer& Parsed = Layers.AddDefaulted_GetRef();
			if (!Reader.CheckKeys(*Item, UVLayerFields, { TEXT("source") }, LayerWhat) || !ReadUVLayer(Reader, *Item, 1, InContext.BodySurface, Parsed, LayerWhat))
			{
				return Done(Reader, OutError);
			}
		}
		if (CheckBodyLayout(Reader, InContext, LayoutId, Revision, What))
		{
			Finish(Reader, Layers, InContext, OutState);
		}
		return Done(Reader, OutError);
	}

	bool FPrototypeRecipeConverter::ConvertSchema2(const TSharedRef<FJsonObject>& InObject, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError)
	{
		using namespace PrototypeRecipe;
		FReader Reader;
		const FString What = TEXT("schema 2 recipe");
		const TArray<FString> TopKeys = { TEXT("schema"), TEXT("layout_id"), TEXT("reference_revision"), TEXT("layers") };
		int32 Schema = 0;
		FString LayoutId;
		FString Revision;
		TArray<TSharedPtr<FJsonValue>> Items;
		if (!Reader.CheckKeys(*InObject, TopKeys, TopKeys, What))
		{
			Reader.Error = TEXT("Unknown or missing mixed recipe fields: ") + Reader.Error;
			return Done(Reader, OutError);
		}
		if (!Reader.Integer(*InObject, TEXT("schema"), 2, true, Schema, What) || Schema != 2)
		{
			Reader.Fail(TEXT("Unsupported mixed tattoo recipe schema"));
			return Done(Reader, OutError);
		}
		if (!Reader.String(*InObject, TEXT("layout_id"), FString(), true, LayoutId, What) || !Reader.String(*InObject, TEXT("reference_revision"), FString(), true, Revision, What)
			|| LayoutId.IsEmpty() || Revision.IsEmpty())
		{
			Reader.Fail(TEXT("A layout and reference revision are required"));
			return Done(Reader, OutError);
		}
		if (!Reader.List(*InObject, TEXT("layers"), true, Items, What))
		{
			return Done(Reader, OutError);
		}

		TArray<FParsedLayer> Layers;
		for (int32 Index = 0; Index < Items.Num(); ++Index)
		{
			const FString LayerWhat = FString::Printf(TEXT("layer %d"), Index);
			const TSharedPtr<FJsonObject> Item = Items[Index].IsValid() && Items[Index]->Type == EJson::Object ? Items[Index]->AsObject() : nullptr;
			FString Kind;
			if (!Item.IsValid() || !Item->TryGetStringField(TEXT("kind"), Kind) || Item->TryGetField(TEXT("kind"))->Type != EJson::String
				|| (Kind != TEXT("uv") && Kind != TEXT("stamp")))
			{
				Reader.Fail(FString::Printf(TEXT("Unknown or missing mixed layer kind (%s)."), *LayerWhat));
				return Done(Reader, OutError);
			}
			const TSharedRef<FJsonObject> Fields = MakeShared<FJsonObject>(*Item);
			Fields->RemoveField(TEXT("kind"));

			FParsedLayer& Parsed = Layers.AddDefaulted_GetRef();
			if (Kind == TEXT("uv"))
			{
				if (!Reader.CheckKeys(*Fields, UVLayerFields, { TEXT("source") }, LayerWhat) || !ReadUVLayer(Reader, *Fields, 2, InContext.BodySurface, Parsed, LayerWhat))
				{
					return Done(Reader, OutError);
				}
				continue;
			}

			TSharedPtr<FJsonObject> Anchor;
			if (!Reader.Object(*Fields, TEXT("anchor"), Anchor, LayerWhat) || !Reader.CheckKeys(*Fields, StampFields, { TEXT("source"), TEXT("anchor") }, LayerWhat)
				|| !Reader.CheckKeys(*Anchor, AnchorFields, { TEXT("mesh"), TEXT("revision"), TEXT("triangle"), TEXT("barycentric"), TEXT("right"), TEXT("up"), TEXT("normal") },
					LayerWhat + TEXT(" anchor"))
				|| !ReadStampFields(Reader, *Fields, Parsed, LayerWhat))
			{
				return Done(Reader, OutError);
			}
			FString Mesh;
			if (!Reader.String(*Anchor, TEXT("mesh"), FString(), true, Mesh, LayerWhat) || !Mesh.StartsWith(TEXT("/"), ESearchCase::CaseSensitive))
			{
				Reader.Fail(FString::Printf(TEXT("%s: Surface anchor requires an Unreal mesh path."), *LayerWhat));
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Anchor, TEXT("revision"), FString(), true, Parsed.AnchorRevision, LayerWhat) || !IsRevision(Parsed.AnchorRevision))
			{
				Reader.Fail(FString::Printf(TEXT("%s: Invalid surface reference revision."), *LayerWhat));
				return Done(Reader, OutError);
			}
			if (!ReadAnchorFrame(Reader, *Anchor, Parsed.Layer.Stamp.Anchor, LayerWhat))
			{
				return Done(Reader, OutError);
			}
			// Schema 2 stamps are body-only (Anchor.Surface = Body, Scope = PrimarySurface).
			Parsed.Layer.Stamp.Anchor.Surface = InContext.BodySurface;
			Parsed.Layer.Stamp.Scope = ECharacterTattooBuilderStampScope::PrimarySurface;
		}
		if (CheckBodyLayout(Reader, InContext, LayoutId, Revision, What))
		{
			Finish(Reader, Layers, InContext, OutState);
		}
		return Done(Reader, OutError);
	}

	bool FPrototypeRecipeConverter::ConvertSchema3(const TSharedRef<FJsonObject>& InObject, const FPrototypeRecipeContext& InContext, FCharacterTattooBuilderState& OutState, FText& OutError)
	{
		using namespace PrototypeRecipe;
		FReader Reader;
		const FString What = TEXT("schema 3 recipe");
		const TArray<FString> TopKeys = { TEXT("schema"), TEXT("profiles"), TEXT("layers") };
		if (!Reader.CheckKeys(*InObject, TopKeys, TopKeys, What))
		{
			Reader.Error = TEXT("Unknown or missing skin recipe fields: ") + Reader.Error;
			return Done(Reader, OutError);
		}
		TArray<TSharedPtr<FJsonValue>> ProfileItems;
		TArray<TSharedPtr<FJsonValue>> Items;
		if (!Reader.List(*InObject, TEXT("profiles"), true, ProfileItems, What) || !Reader.List(*InObject, TEXT("layers"), true, Items, What))
		{
			return Done(Reader, OutError);
		}
		int32 Schema = 0;
		if (!Reader.Integer(*InObject, TEXT("schema"), 3, true, Schema, What) || Schema != 3)
		{
			Reader.Fail(TEXT("Unsupported skin recipe schema"));
			return Done(Reader, OutError);
		}
		if (ProfileItems.IsEmpty())
		{
			Reader.Fail(TEXT("Skin recipe requires surface profiles and a layer list"));
			return Done(Reader, OutError);
		}

		// Profiles: region -> reference fingerprint; the body profile's layout is checked against the body surface data.
		TMap<FString, FString> ReferenceFingerprints;
		FString BodyLayoutId;
		FString BodyLayoutRevision;
		for (int32 Index = 0; Index < ProfileItems.Num(); ++Index)
		{
			const FString ProfileWhat = FString::Printf(TEXT("profile %d"), Index);
			const TSharedPtr<FJsonObject> Profile = ProfileItems[Index].IsValid() && ProfileItems[Index]->Type == EJson::Object ? ProfileItems[Index]->AsObject() : nullptr;
			TSharedPtr<FJsonObject> Reference;
			if (!Profile.IsValid())
			{
				Reader.Fail(FString::Printf(TEXT("Invalid skin surface profile (%s)."), *ProfileWhat));
				return Done(Reader, OutError);
			}
			FString Region, LayoutId, LayoutRevision, UVMode, Kind, Asset, StateRevision, GeometryRevision;
			int32 UVChannel = 0;
			if (!Reader.CheckKeys(*Profile, ProfileFields, { TEXT("region"), TEXT("reference"), TEXT("layout_id"), TEXT("layout_revision"), TEXT("uv_mode") }, ProfileWhat)
				|| !Reader.Object(*Profile, TEXT("reference"), Reference, ProfileWhat)
				|| !Reader.CheckKeys(*Reference, ReferenceFields, ReferenceFields, ProfileWhat + TEXT(" reference")))
			{
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Profile, TEXT("region"), FString(), true, Region, ProfileWhat) || (Region != TEXT("body") && Region != TEXT("face")))
			{
				Reader.Fail(FString::Printf(TEXT("Invalid skin surface profile (%s)."), *ProfileWhat));
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Reference, TEXT("kind"), FString(), true, Kind, ProfileWhat) || (Kind != TEXT("skeletal_mesh") && Kind != TEXT("character_face")))
			{
				Reader.Fail(FString::Printf(TEXT("Unknown skin reference resolver (%s)."), *ProfileWhat));
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Reference, TEXT("asset"), FString(), true, Asset, ProfileWhat) || !IsDurablePath(Asset))
			{
				Reader.Fail(FString::Printf(TEXT("Skin reference requires a durable asset path (%s: %s)."), *ProfileWhat, *Asset));
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Reference, TEXT("state_revision"), FString(), true, StateRevision, ProfileWhat)
				|| !Reader.String(*Reference, TEXT("geometry_revision"), FString(), true, GeometryRevision, ProfileWhat)
				|| !IsRevision(StateRevision) || !IsRevision(GeometryRevision))
			{
				Reader.Fail(FString::Printf(TEXT("Skin reference requires state and geometry revisions (%s)."), *ProfileWhat));
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Profile, TEXT("uv_mode"), FString(), true, UVMode, ProfileWhat))
			{
				return Done(Reader, OutError);
			}
			const bool bFace = Region == TEXT("face");
			if (Kind != (bFace ? TEXT("character_face") : TEXT("skeletal_mesh")) || UVMode != (bFace ? TEXT("native") : TEXT("transfer")))
			{
				Reader.Fail(FString::Printf(TEXT("Face uses native UVs; body uses its validated transfer (%s)."), *ProfileWhat));
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Profile, TEXT("layout_id"), FString(), true, LayoutId, ProfileWhat) || !Reader.String(*Profile, TEXT("layout_revision"), FString(), true, LayoutRevision, ProfileWhat)
				|| LayoutId.IsEmpty() || LayoutRevision.IsEmpty())
			{
				Reader.Fail(FString::Printf(TEXT("Surface profile requires an authoring layout and revision (%s)."), *ProfileWhat));
				return Done(Reader, OutError);
			}
			if (!Reader.Integer(*Profile, TEXT("uv_channel"), 0, false, UVChannel, ProfileWhat) || UVChannel != 0)
			{
				Reader.Fail(FString::Printf(TEXT("Only the validated skin UV0 channel is supported (%s)."), *ProfileWhat));
				return Done(Reader, OutError);
			}
			if (ReferenceFingerprints.Contains(Region))
			{
				Reader.Fail(TEXT("Duplicate surface profile"));
				return Done(Reader, OutError);
			}
			ReferenceFingerprints.Add(Region, FingerprintReference(*Reference));
			if (!bFace)
			{
				BodyLayoutId = LayoutId;
				BodyLayoutRevision = LayoutRevision;
			}
		}

		TArray<FParsedLayer> Layers;
		for (int32 Index = 0; Index < Items.Num(); ++Index)
		{
			const FString LayerWhat = FString::Printf(TEXT("layer %d"), Index);
			const TSharedPtr<FJsonObject> Item = Items[Index].IsValid() && Items[Index]->Type == EJson::Object ? Items[Index]->AsObject() : nullptr;
			const TSharedPtr<FJsonValue> KindValue = Item.IsValid() ? Item->TryGetField(TEXT("kind")) : nullptr;
			const FString Kind = KindValue.IsValid() && KindValue->Type == EJson::String ? KindValue->AsString() : FString();
			if (!KindValue.IsValid() || (Kind != TEXT("uv") && Kind != TEXT("stamp")))
			{
				Reader.Fail(FString::Printf(TEXT("Unknown regional layer kind (%s)."), *LayerWhat));
				return Done(Reader, OutError);
			}
			const TSharedRef<FJsonObject> Fields = MakeShared<FJsonObject>(*Item);
			Fields->RemoveField(TEXT("kind"));

			auto RegionSurface = [&InContext](const FString& InRegion) { return InRegion == TEXT("face") ? InContext.FaceSurface : InContext.BodySurface; };
			auto ReadRegion = [&Reader, &ReferenceFingerprints, &LayerWhat](const FJsonObject& InFields, const TCHAR* InKey, FString& OutRegion)
			{
				if (!InFields.HasField(InKey))
				{
					return Reader.Fail(FString::Printf(TEXT("%s: %s is required (serialized layers cannot default it)."), *LayerWhat, InKey));
				}
				if (!Reader.String(InFields, InKey, FString(), true, OutRegion, LayerWhat) || (OutRegion != TEXT("body") && OutRegion != TEXT("face")))
				{
					return Reader.Fail(FString::Printf(TEXT("%s: invalid %s."), *LayerWhat, InKey));
				}
				if (!ReferenceFingerprints.Contains(OutRegion))
				{
					return Reader.Fail(FString::Printf(TEXT("%s: Layer has no matching surface profile (%s)."), *LayerWhat, *OutRegion));
				}
				return true;
			};

			FParsedLayer& Parsed = Layers.AddDefaulted_GetRef();
			if (Kind == TEXT("uv"))
			{
				TArray<FString> Allowed = UVLayerFields;
				Allowed.Add(TEXT("region"));
				FString Region;
				if (!Reader.CheckKeys(*Fields, Allowed, { TEXT("source") }, LayerWhat) || !ReadRegion(*Fields, TEXT("region"), Region)
					|| !ReadUVLayer(Reader, *Fields, 3, RegionSurface(Region), Parsed, LayerWhat))
				{
					return Done(Reader, OutError);
				}
				continue;
			}

			if (!Fields->HasField(TEXT("primary_region")) || !Fields->HasField(TEXT("scope")) || !Fields->HasField(TEXT("anchor")))
			{
				Reader.Fail(FString::Printf(TEXT("%s: Stamp requires an explicit primary region, scope and anchor."), *LayerWhat));
				return Done(Reader, OutError);
			}
			TArray<FString> Allowed = StampFields;
			Allowed.Append({ TEXT("primary_region"), TEXT("scope") });
			TSharedPtr<FJsonObject> Anchor;
			FString Region;
			FString Scope;
			if (!Reader.CheckKeys(*Fields, Allowed, { TEXT("source"), TEXT("anchor") }, LayerWhat) || !Reader.Object(*Fields, TEXT("anchor"), Anchor, LayerWhat)
				|| !Reader.CheckKeys(*Anchor, SkinAnchorFields, { TEXT("reference_revision"), TEXT("triangle"), TEXT("barycentric"), TEXT("right"), TEXT("up"), TEXT("normal") },
					LayerWhat + TEXT(" anchor"))
				|| !ReadRegion(*Fields, TEXT("primary_region"), Region))
			{
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Fields, TEXT("scope"), FString(), true, Scope, LayerWhat) || (Scope != TEXT("skin") && Scope != TEXT("primary")))
			{
				Reader.Fail(FString::Printf(TEXT("%s: Invalid shared surface stamp (scope)."), *LayerWhat));
				return Done(Reader, OutError);
			}
			if (!Reader.String(*Anchor, TEXT("reference_revision"), FString(), true, Parsed.AnchorRevision, LayerWhat) || !IsRevision(Parsed.AnchorRevision))
			{
				Reader.Fail(FString::Printf(TEXT("%s: Invalid skin anchor reference revision."), *LayerWhat));
				return Done(Reader, OutError);
			}
			if (!ReadAnchorFrame(Reader, *Anchor, Parsed.Layer.Stamp.Anchor, LayerWhat) || !ReadStampFields(Reader, *Fields, Parsed, LayerWhat))
			{
				return Done(Reader, OutError);
			}
			if (Parsed.AnchorRevision != ReferenceFingerprints.FindChecked(Region))
			{
				Reader.Fail(FString::Printf(TEXT("%s: Skin anchor belongs to a different authored reference."), *LayerWhat));
				return Done(Reader, OutError);
			}
			Parsed.Layer.Stamp.Anchor.Surface = RegionSurface(Region);
			Parsed.Layer.Stamp.Scope = Scope == TEXT("skin") ? ECharacterTattooBuilderStampScope::Skin : ECharacterTattooBuilderStampScope::PrimarySurface;
		}

		if (ReferenceFingerprints.Contains(TEXT("body")) && !CheckBodyLayout(Reader, InContext, BodyLayoutId, BodyLayoutRevision, TEXT("the body profile")))
		{
			return Done(Reader, OutError);
		}
		Finish(Reader, Layers, InContext, OutState);
		return Done(Reader, OutError);
	}

	FString FPrototypeRecipeConverter::FingerprintReference(const FJsonObject& InReference)
	{
		// json.dumps(asdict(reference), sort_keys=True, separators=(',', ':')): the 4 text fields in key order.
		TArray<FString> Keys;
		for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : InReference.Values)
		{
			Keys.Add(FString(Pair.Key.ToView()));
		}
		Keys.Sort([](const FString& InA, const FString& InB) { return FCString::Strcmp(*InA, *InB) < 0; });
		FString Text = TEXT("{");
		for (int32 Index = 0; Index < Keys.Num(); ++Index)
		{
			if (Index > 0)
			{
				Text += TEXT(",");
			}
			PrototypeRecipe::AppendPythonJsonString(Text, Keys[Index]);
			Text += TEXT(":");
			const TSharedPtr<FJsonValue> Value = InReference.TryGetField(Keys[Index]);
			PrototypeRecipe::AppendPythonJsonString(Text, Value.IsValid() ? Value->AsString() : FString());
		}
		Text += TEXT("}");
		return PrototypeRecipe::Sha256Hex(Text);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
