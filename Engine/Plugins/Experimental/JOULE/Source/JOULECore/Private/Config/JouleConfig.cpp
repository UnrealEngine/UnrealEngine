// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULE/Core/JouleConfig.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/CString.h"
#include "Misc/StringBuilder.h"
#include "UObject/UnrealType.h"

FJOULEConfig FJOULEConfig::Default = FJOULEConfig{};

static constexpr TCHAR GConfigDoubleFormat[] = TEXT("%.17g");
static constexpr TCHAR GConfigFloatFormat[] = TEXT("%.9g");
static constexpr const TCHAR* GConfigComment = TEXT("#");

static FString LeafToText(const FProperty& Leaf, const void* Value)
{
	if (const FBoolProperty* Bool = CastField<FBoolProperty>(&Leaf))
	{
		return Bool->GetPropertyValue(Value) ? TEXT("true") : TEXT("false");
	}

	if (const FDoubleProperty* Double = CastField<FDoubleProperty>(&Leaf))
	{
		return FString::Printf(GConfigDoubleFormat, Double->GetPropertyValue(Value));
	}

	if (const FFloatProperty* Float = CastField<FFloatProperty>(&Leaf))
	{
		return FString::Printf(GConfigFloatFormat, Float->GetPropertyValue(Value));
	}

	FString Text;
	Leaf.ExportText_Direct(Text, Value, Value, nullptr, PPF_None);

	return Text;
}

static bool LeafFromText(const FProperty& Leaf, const FString& Text, void* Value)
{
	if (const FBoolProperty* Bool = CastField<FBoolProperty>(&Leaf))
	{
		Bool->SetPropertyValue(Value, Text.ToBool());
		return true;
	}

	if (const FDoubleProperty* Double = CastField<FDoubleProperty>(&Leaf))
	{
		Double->SetPropertyValue(Value, FCString::Atod(*Text));
		return true;
	}

	if (const FFloatProperty* Float = CastField<FFloatProperty>(&Leaf))
	{
		Float->SetPropertyValue(Value, FCString::Atof(*Text));
		return true;
	}

	return Leaf.ImportText_Direct(*Text, Value, nullptr, PPF_None) != nullptr;
}

static void AppendStructText(TStringBuilder<4096>& Out, const UStruct* Struct, const void* Value, const FString& Prefix)
{
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		const FString Name = Prefix.IsEmpty() ? It->GetName() : Prefix + TEXT(".") + It->GetName();
		const void* Leaf = It->ContainerPtrToValuePtr<void>(Value);
		if (const FStructProperty* Nested = CastField<FStructProperty>(*It))
		{
			AppendStructText(Out, Nested->Struct, Leaf, Name);
			continue;
		}

		Out << Name << TEXT('=') << LeafToText(**It, Leaf) << TEXT("\r\n");
	}
}

FString JOULE::ConfigToText(const FJOULEConfig& Config)
{
	TStringBuilder<4096> Out;
	AppendStructText(Out, FJOULEConfig::StaticStruct(), &Config, FString());

	return FString(Out.ToView());
}

bool JOULE::ConfigFromText(const FString& Text, FJOULEConfig& OutConfig)
{
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);

	bool bAllApplied = true;
	for (const FString& RawLine : Lines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (Line.IsEmpty() || Line.StartsWith(GConfigComment))
		{
			continue;
		}

		FString Key;
		FString Value;
		if (!Line.Split(TEXT("="), &Key, &Value))
		{
			JOULE_LOG(Warning, Config, "Cannot parse '%ls'", *Line);
			bAllApplied = false;
			continue;
		}

		TArray<FString> Path;
		Key.TrimStartAndEnd().ParseIntoArray(Path, TEXT("."));
		const UStruct* Struct = FJOULEConfig::StaticStruct();
		void* Container = &OutConfig;
		const FProperty* Leaf = nullptr;
		for (int32 i = 0; i < Path.Num(); ++i)
		{
			const FProperty* Prop = FindFProperty<FProperty>(Struct, *Path[i]);
			if (!Prop)
			{
				break;
			}

			Container = Prop->ContainerPtrToValuePtr<void>(Container);
			if (i + 1 == Path.Num())
			{
				Leaf = Prop;
				break;
			}

			const FStructProperty* Nested = CastField<FStructProperty>(Prop);
			if (!Nested)
			{
				break;
			}

			Struct = Nested->Struct;
		}

		if (!Leaf)
		{
			JOULE_LOG(Warning, Config, "Unknown knob '%ls'", *Key);
			bAllApplied = false;
			continue;
		}

		if (!LeafFromText(*Leaf, Value.TrimStartAndEnd(), Container))
		{
			JOULE_LOG(Warning, Config, "Cannot apply '%ls'", *Line);
			bAllApplied = false;
		}
	}

	return bAllApplied;
}
