// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialConverter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/IConsoleManager.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Math/Quat.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AxisDisplayInfo.h"

namespace
{
	// Off by default: LUF spatial conversion is experimental and this is the kill switch to disable
	// it in the field without a rebuild if it needs to come back out after landing.
	TAutoConsoleVariable<bool> CVarEnableLUFSpatialConversion(
		TEXT("ToolsetRegistry.EnableLUFSpatialConversion"),
		false,
		TEXT("Experimental. When true, and the editor's axis display convention is set to LUF ")
		TEXT("(Left-Up-Forward), tool-call spatial values (vectors, rotators, transforms) convert ")
		TEXT("to/from LUF at the JSON boundary via FSpatialConverter. Does not affect the LUF usage ")
		TEXT("instructions surfaced elsewhere (AI Assistant context, MCP initialize, execute_python's ")
		TEXT("luf namespace), which key off the editor's axis display mode directly."),
		ECVF_Default);

	// ToLUFEuler() derives its result from a quaternion and commonly leaves near-zero denormals;
	// clamp them so a value that's conceptually 0 doesn't round-trip through JSON as e.g. 1e-14.
	// (No shared engine utility does this: ComponentTransformDetails, SplinePointDetails,
	// SGraphPinVector, and the Verse struct customizations each re-derive the same clamp locally.)
	FVector SanitizeNearZero(const FVector& InVector)
	{
		auto Clamp = [](double Value) { return FMath::IsNearlyZero(Value) ? 0.0 : Value; };
		return FVector(Clamp(InVector.X), Clamp(InVector.Y), Clamp(InVector.Z));
	}

	double SanitizeNearZero(double Value)
	{
		return FMath::IsNearlyZero(Value) ? 0.0 : Value;
	}

	// Engine.X = Forward, Engine.Y = Right, Engine.Z = Up. LUF relabels Right as Left, the same
	// physical axis pointing the opposite way, so this is a negation on top of the slot each
	// labeled component always occupies (see VerseLiteralClipboard::MakeEngineVectorFromLUF).
	// bIsScale skips the negation: a scale isn't directional, so Left is just Y unchanged.
	FVector VectorFromLUFComponents(double Left, double Up, double Forward, bool bIsScale)
	{
		const double EngineY = bIsScale ? Left : SanitizeNearZero(-Left);
		return FVector(Forward, EngineY, Up);
	}

	void VectorToLUFComponents(
		const FVector& EngineVector, double& OutLeft, double& OutUp, double& OutForward, bool bIsScale)
	{
		OutLeft = bIsScale ? EngineVector.Y : SanitizeNearZero(-EngineVector.Y);
		OutUp = EngineVector.Z;
		OutForward = EngineVector.X;
	}

	// Pitch/Yaw/Roll are read/written as LUF Left/Up/Forward degrees respectively, matching the
	// convention used by the Left/Up/Forward rotation widgets in the Details panel.
	FRotator RotatorFromLUFDegrees(double LeftDeg, double UpDeg, double ForwardDeg)
	{
		const FVector EulerRadsLUF = FMath::DegreesToRadians(FVector(LeftDeg, UpDeg, ForwardDeg));
		const FQuat Quat = FQuat::MakeFromLUFEuler(
			TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal>(EulerRadsLUF.X, EulerRadsLUF.Y, EulerRadsLUF.Z))
			.GetNormalized();
		return Quat.Rotator();
	}

	void RotatorToLUFDegrees(
		const FRotator& EngineRotator, double& OutLeftDeg, double& OutUpDeg, double& OutForwardDeg)
	{
		const FQuat Quat = EngineRotator.Quaternion().GetNormalized();
		const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> EulerRadsLUF = Quat.ToLUFEuler();
		const FVector EulerDegLUF = FMath::RadiansToDegrees(SanitizeNearZero(
			FVector(EulerRadsLUF.Get<0>(), EulerRadsLUF.Get<1>(), EulerRadsLUF.Get<2>())));
		OutLeftDeg = EulerDegLUF.X;
		OutUpDeg = EulerDegLUF.Y;
		OutForwardDeg = EulerDegLUF.Z;
	}

	// Shared shape for both Vector's and Rotator's LUF-mode JSON: three required number fields.
	TSharedPtr<FJsonObject> BuildLeftUpForwardSchema()
	{
		TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("type"), TEXT("object"));
		TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Required;
		for (const TCHAR* FieldName : { TEXT("left"), TEXT("up"), TEXT("forward") })
		{
			TSharedPtr<FJsonObject> NumberSchema = MakeShared<FJsonObject>();
			NumberSchema->SetStringField(TEXT("type"), TEXT("number"));
			Properties->SetObjectField(FieldName, NumberSchema);
			Required.Add(MakeShared<FJsonValueString>(FieldName));
		}
		Schema->SetObjectField(TEXT("properties"), Properties);
		Schema->SetArrayField(TEXT("required"), Required);
		return Schema;
	}

	// A plain filter (no CustomCb) avoids recursing back into the registry's converters, while still
	// picking up the property's own description (same pattern as
	// FToolsetEnumConverter::PropertyToJsonSchema). "default" is each converter's own separate
	// responsibility via PropertyToDefault, so strip whatever this pass happened to collect.
	TSharedPtr<FJsonObject> PlainPropertySchema(TNotNull<const FProperty*> Property)
	{
		FJsonSchemaPropertyFilter PlainFilter;
		TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Property, PlainFilter);
		if (Schema.IsValid())
		{
			Schema->RemoveField(TEXT("default"));
		}
		return Schema;
	}
}

namespace UE::ToolsetRegistry
{
	TOptional<EAxisList::Type> FSpatialConverter::TestOverrideCoordinateSystem;
	TOptional<bool> FSpatialConverter::TestOverrideSpatialConversionEnabled;

	bool FSpatialConverter::IsLUFDisplayMode()
	{
		const bool bSpatialConversionEnabled = TestOverrideSpatialConversionEnabled.IsSet()
			? TestOverrideSpatialConversionEnabled.GetValue()
			: CVarEnableLUFSpatialConversion.GetValueOnAnyThread();
		if (!bSpatialConversionEnabled)
		{
			return false;
		}
		const EAxisList::Type CoordinateSystem = TestOverrideCoordinateSystem.IsSet()
			? TestOverrideCoordinateSystem.GetValue()
			: AxisDisplayInfo::GetAxisDisplayCoordinateSystem();
		return CoordinateSystem == EAxisList::LeftUpForward;
	}

	TSharedPtr<FJsonObject> FSpatialConverter::VectorJsonSchema()
	{
		return IsLUFDisplayMode()
			? BuildLeftUpForwardSchema()
			: ToolsetStructToJsonSchema(TBaseStructure<FVector>::Get());
	}

	TSharedPtr<FJsonObject> FSpatialConverter::VectorJsonSchema(TNotNull<const FProperty*> Property)
	{
		if (!IsLUFDisplayMode())
		{
			return PlainPropertySchema(Property);
		}
		TSharedPtr<FJsonObject> Schema = BuildLeftUpForwardSchema();
		ApplyPropertyDescription(Schema, Property);
		return Schema;
	}

	TSharedPtr<FJsonValue> FSpatialConverter::VectorToJson(const FVector& EngineVector, bool bIsScale)
	{
		if (!IsLUFDisplayMode())
		{
			return MakeShared<FJsonValueObject>(
				ToolsetStructToJsonData(TBaseStructure<FVector>::Get(), &EngineVector));
		}
		double Left = 0.0, Up = 0.0, Forward = 0.0;
		VectorToLUFComponents(EngineVector, Left, Up, Forward, bIsScale);
		TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("left"), Left);
		Object->SetNumberField(TEXT("up"), Up);
		Object->SetNumberField(TEXT("forward"), Forward);
		return MakeShared<FJsonValueObject>(Object);
	}

	bool FSpatialConverter::JsonToVector(
		const TSharedPtr<FJsonValue>& JsonValue, FVector& OutVector, bool bIsScale,
		TArray<FJsonImportDiagnostic>* OutDiagnostics)
	{
		const TSharedPtr<FJsonObject>* ParsedObject = nullptr;
		if (!JsonValue->TryGetObject(ParsedObject) || !ParsedObject || !ParsedObject->IsValid())
		{
			return false;
		}
		const TSharedPtr<FJsonObject>& JsonObject = *ParsedObject;
		double Left = 0.0, Up = 0.0, Forward = 0.0;
		if (JsonObject->TryGetNumberField(TEXT("left"), Left) &&
			JsonObject->TryGetNumberField(TEXT("up"), Up) &&
			JsonObject->TryGetNumberField(TEXT("forward"), Forward))
		{
			OutVector = VectorFromLUFComponents(Left, Up, Forward, bIsScale);
			return true;
		}
		return ToolsetJsonDataToStruct(
			JsonObject.ToSharedRef(), TBaseStructure<FVector>::Get(), &OutVector, OutDiagnostics);
	}

	TSharedPtr<FJsonObject> FSpatialConverter::RotatorJsonSchema()
	{
		return IsLUFDisplayMode()
			? BuildLeftUpForwardSchema()
			: ToolsetStructToJsonSchema(TBaseStructure<FRotator>::Get());
	}

	TSharedPtr<FJsonObject> FSpatialConverter::RotatorJsonSchema(TNotNull<const FProperty*> Property)
	{
		if (!IsLUFDisplayMode())
		{
			return PlainPropertySchema(Property);
		}
		TSharedPtr<FJsonObject> Schema = BuildLeftUpForwardSchema();
		ApplyPropertyDescription(Schema, Property);
		return Schema;
	}

	void FSpatialConverter::ApplyPropertyDescription(
		const TSharedPtr<FJsonObject>& Schema, TNotNull<const FProperty*> Property)
	{
		if (!Schema.IsValid())
		{
			return;
		}
		const TSharedPtr<FJsonObject> PlainSchema = PlainPropertySchema(Property);
		FString Description;
		if (PlainSchema.IsValid() && PlainSchema->TryGetStringField(TEXT("description"), Description) &&
			!Description.IsEmpty())
		{
			Schema->SetStringField(TEXT("description"), Description);
		}
	}

	TSharedPtr<FJsonValue> FSpatialConverter::RotatorToJson(const FRotator& EngineRotator)
	{
		if (!IsLUFDisplayMode())
		{
			return MakeShared<FJsonValueObject>(
				ToolsetStructToJsonData(TBaseStructure<FRotator>::Get(), &EngineRotator));
		}
		double Left = 0.0, Up = 0.0, Forward = 0.0;
		RotatorToLUFDegrees(EngineRotator, Left, Up, Forward);
		TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("left"), Left);
		Object->SetNumberField(TEXT("up"), Up);
		Object->SetNumberField(TEXT("forward"), Forward);
		return MakeShared<FJsonValueObject>(Object);
	}

	bool FSpatialConverter::JsonToRotator(
		const TSharedPtr<FJsonValue>& JsonValue, FRotator& OutRotator,
		TArray<FJsonImportDiagnostic>* OutDiagnostics)
	{
		const TSharedPtr<FJsonObject>* ParsedObject = nullptr;
		if (!JsonValue->TryGetObject(ParsedObject) || !ParsedObject || !ParsedObject->IsValid())
		{
			return false;
		}
		const TSharedPtr<FJsonObject>& JsonObject = *ParsedObject;
		double Left = 0.0, Up = 0.0, Forward = 0.0;
		if (JsonObject->TryGetNumberField(TEXT("left"), Left) &&
			JsonObject->TryGetNumberField(TEXT("up"), Up) &&
			JsonObject->TryGetNumberField(TEXT("forward"), Forward))
		{
			OutRotator = RotatorFromLUFDegrees(Left, Up, Forward);
			return true;
		}
		return ToolsetJsonDataToStruct(
			JsonObject.ToSharedRef(), TBaseStructure<FRotator>::Get(), &OutRotator, OutDiagnostics);
	}
}
