// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseControlRigReflection.h"

#include "Assets/AssetTypes.h"
#if WITH_EDITOR
#include "ControlRigBlueprintLegacy.h"
#endif
#include "ControlRigBlueprintGeneratedClass.h"
#include "ControlRigRuntimeAsset.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "UObject/UnrealType.h"
#include "VerseAssetReflection.h"
#include "VerseVM/VVMNames.h"

namespace verse::ControlRigReflection
{
	bool bEnableVerseControlRigReflection = false;
	FAutoConsoleVariableRef CVarEnableVerseControlRigReflection(
		TEXT("Verse.EnableVerseControlRigReflection"),
		bEnableVerseControlRigReflection,
		TEXT("Reflect control rigs in asset digest (true/false)")
	);

#if WITH_VERSE_COMPILER

	FString FControlRigBlueprintAssetReflectionOverride::GetAssetObjectPath(const FAssetData& AssetData) const
	{
		if (!bEnableVerseControlRigReflection)
		{
			return FString();
		}

		if (AssetData.AssetClassPath == GetControlRigBlueprintAssetPath())
		{
			FString GeneratedClass;
			AssetData.GetTagValue("GeneratedClass", GeneratedClass);
			// GeneratedClass == "/Script/ControlRig.ControlRigBlueprintGeneratedClass'/MyProject/MyFolder/MyPackage.MyClass_C"
			const TCHAR* GeneratedClassString = TEXT("/Script/ControlRig.ControlRigBlueprintGeneratedClass'");
			int32 FoundIndex = GeneratedClass.Find(GeneratedClassString);
			if (FoundIndex != INDEX_NONE)
			{
				GeneratedClass.RemoveAt(FoundIndex, FCString::Strlen(GeneratedClassString));
				GeneratedClass.RemoveAt(GeneratedClass.Len() - 1);
				return GeneratedClass;
			}
		}
		else if (AssetData.AssetClassPath == GetControlRigBlueprintGeneratedClassAssetPath())
		{
			return AssetData.GetObjectPathString();
		}
		return FString();
	}

	FString FControlRigBlueprintAssetReflectionOverride::GetAssetName(const FAssetData& AssetData) const
	{
		FString AssetName = AssetData.AssetName.ToString();
		if (AssetData.AssetClassPath == GetControlRigBlueprintAssetPath())
		{
			return AssetData.AssetName.ToString();
		}
		else if (AssetData.AssetClassPath == GetControlRigBlueprintGeneratedClassAssetPath())
		{
			const int32 FoundIndex = AssetName.Find(TEXT("_c"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
			if (ensure(FoundIndex != INDEX_NONE))
			{
				const int32 LenOf_C = 2;
				AssetName.RemoveAt(FoundIndex, LenOf_C);
				return AssetName;
			}
		}
		return FString();
	}
	
	const FTopLevelAssetPath& FControlRigBlueprintAssetReflectionOverride::GetControlRigBlueprintAssetPath()
	{
		static FTopLevelAssetPath ControlRigBlueprint = FTopLevelAssetPath("/Script/ControlRigDeveloper", "ControlRigBlueprint");
		return ControlRigBlueprint;
	}

	const FTopLevelAssetPath& FControlRigBlueprintAssetReflectionOverride::GetControlRigBlueprintGeneratedClassAssetPath()
	{
		static FTopLevelAssetPath ControlRigBlueprintGeneratedClass = UControlRigBlueprintGeneratedClass::StaticClass()->GetStructPathName();
		return ControlRigBlueprintGeneratedClass;
	}

	const FTopLevelAssetPath& FControlRigBlueprintAssetReflectionOverride::GetVerseControlRigClassAssetPath()
	{
		static FTopLevelAssetPath VerseControlRigBlueprint = control_rig_blueprint::StaticClass()->GetStructPathName();
		return VerseControlRigBlueprint;
	}

	FControlRigReflection::FControlRigReflection(const FString& AssetTypeName)
		: Verse::AssetReflection::FInstancedAssetImpl(AssetTypeName)
	{
	}

	bool FControlRigReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
	{
		
		if (!bEnableVerseControlRigReflection)
		{
			return false;
		}

		if (!Input.bIsSceneGraphEnabled || !Input.bIsSceneGraphAnimationEnabled)
		{
			return false;
		}

		if (Input.bProjectRequiresInternalAPI)
		{
			return true;
		}

		if (const FVerseAssetConfig* ControlRigFoundConfig = Input.AssetsConfig.GetAssetConfig(AssetTypeName))
		{
			if (ControlRigFoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion))
			{
				return true;
			}
		}

		return false;
	}

	void FControlRigReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
	{
		FDefinition AssetDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::None), .AccessLevel = EAccessLevel::Public };

		Output.PreloadAsset(Input.Asset.Data);
		Output.AddFragment(
			{
				MoveTemp(AssetDefinition),
			},
			[this](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
			{
				check(Input.Definitions.Num() == 1);
				const FDefinition& AssetDefinition = Input.Definitions[0];
				ReflectInstancedAsset(Output, Input, AssetDefinition);
			}
		);
	}

	void FControlRigReflection::ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& AssetDefinition) const
	{
		TScriptInterface<IRigVMRuntimeAssetInterface> ControlRigInterface = nullptr;

		UControlRigRuntimeAsset* ControlRigRuntimeAsset = Input.Asset.LoadObject<UControlRigRuntimeAsset>();
#if WITH_EDITOR
		UControlRigBlueprint* ControlRigBlueprint = Input.Asset.LoadObject<UControlRigBlueprint>();
#endif
		
		if (ControlRigRuntimeAsset)
		{
			ControlRigInterface = ControlRigRuntimeAsset;
		}
#if WITH_EDITOR
		else if (ControlRigBlueprint)
		{
			ControlRigInterface = ControlRigBlueprint->URigVMBlueprint::GetRuntimeAssetInterface();
		}
#endif

		if (!ControlRigInterface)
		{
			return;
		}

		uLang::CUTF8StringBuilder ClassStringBuilder;
		
		// @experimental
		ClassStringBuilder.AppendFormat(
			"%s@experimental\n",
			*Input.Indent);

		const uLang::CUTF8String ObjectPathString = FULangConversionUtils::FStringToULangStr(Input.Asset.GetObjectPathString());
		ClassStringBuilder.AppendFormat("%s@asset_proxy(\"%s\")\n", *Input.Indent, *ObjectPathString);
		
		// The generated class inherits from skeletal_animation, which is @available{:=4100}. Mirror
		// that constraint so the generated class isn't visible to consumers below 4100.
		ClassStringBuilder.AppendFormat("%s@available{MinUploadedAtFNVersion := 4100}\n", *Input.Indent);

		// AssetName<public> := class<final><public>(skeletal_animation):
		ClassStringBuilder.AppendFormat(
			"%s%s := class<final><public>(skeletal_animation):\n",
			*Input.Indent,
			AssetDefinition.GetNameAndAccessAsString(Input).AsCString());

		if (ControlRigRuntimeAsset)
		{
			ClassStringBuilder.AppendFormat(
				"%sInternalAsset<override> : animation_asset = MakeAsset(control_rig, \"%s\")\n\n",
				*Input.Indent[1],
				TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString()));
		}
		else
		{
			// InternalAsset<override> : animation_asset = external{}
			ClassStringBuilder.AppendFormat(
				"%sInternalAsset<override> : animation_asset = MakeAsset(control_rig_blueprint, \"%s\")\n\n",
				*Input.Indent[1],
				TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString()));
		}

		struct FVariableWriterContext
		{
			FRigVMExternalVariable AssetVariable;
			uLang::CUTF8String VariableGetterFunctionName;
			uLang::CUTF8String VariableSetterFunctionName;
			uLang::CUTF8String VariableVerseName;
			uLang::CUTF8String VariableInternalName;
		};

		struct FCppToVerseConversion
		{
			FString VerseType;
			FString DefaultValue;
			TFunction<void(const FVariableWriterContext&)> SetterAccessorOverride;
			TFunction<void(const FVariableWriterContext&)> GetterAccessorOverride;
		};

		const TMap<FName, FCppToVerseConversion> VariableTypeConversions = {
			{ "double", FCppToVerseConversion{ .VerseType = "float", .DefaultValue = "0.0" }},
			{ "bool", FCppToVerseConversion{ .VerseType = "logic", .DefaultValue = "false" }},
			{ "int32", FCppToVerseConversion{ .VerseType = "int", .DefaultValue = "0" }},
			{ "FRotator", FCppToVerseConversion{ .VerseType = "(/Verse.org/SpatialMath:)rotation", .DefaultValue = "(/Verse.org/SpatialMath:)rotation{}" }},
			{ "FVector", FCppToVerseConversion{
				.VerseType = "(/Verse.org/SpatialMath:)vector3",
				.DefaultValue = "(/Verse.org/SpatialMath:)vector3{}",
				.SetterAccessorOverride = [&](const FVariableWriterContext& Context) -> void
				{
					// SetMyParam<private>(:accessor, NewValue: T)<transacts> : void =
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, NewValue: (/Verse.org/SpatialMath:)vector3)<transacts> : void =\n",
						*Input.Indent[1],
						*Context.VariableSetterFunctionName);

					// set MyParamInternal = NewValue
					ClassStringBuilder.AppendFormat("%sset %s = NewValue\n",
						*Input.Indent[2],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%sSetProperty(\"%s\", %s)\n",
						*Input.Indent[2],
						*Context.VariableVerseName,
						*Context.VariableInternalName);
					
					// SetMyParam<private>(:accessor, MemberName: []char, NewValue: float><transacts> : void
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, MemberName: []char, NewValue: float)<transacts> : void =\n",
						*Input.Indent[1],
						*Context.VariableSetterFunctionName);

					ClassStringBuilder.AppendFormat("%scase(MemberName):\n",
						*Input.Indent[2],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Forward\" => set %s.Forward = NewValue\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Left\" => set %s.Left = NewValue\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Up\" => set %s.Up = NewValue\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => {}\n",
						*Input.Indent[3]);

					ClassStringBuilder.AppendFormat("%sSetProperty(\"%s\", %s)\n",
						*Input.Indent[2],
						*Context.VariableVerseName,
						*Context.VariableInternalName);
				},
				.GetterAccessorOverride = [&](const FVariableWriterContext& Context) -> void
				{
					// GetMyParam<private>(:accessor)<transacts> : T =
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor)<transacts> : (/Verse.org/SpatialMath:)vector3 =\n",
						*Input.Indent[1],
						*Context.VariableGetterFunctionName);

					ClassStringBuilder.AppendFormat("%sreturn %s\n",
						*Input.Indent[2],
						*Context.VariableInternalName);

					// GetMyParam<private>(:accessor, MemberName: []char><transacts> : float
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, MemberName: []char)<transacts> : float =\n",
						*Input.Indent[1],
						*Context.VariableGetterFunctionName);

					ClassStringBuilder.AppendFormat("%scase(MemberName):\n",
						*Input.Indent[2],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Forward\" => return %s.Forward\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Left\" => return %s.Left\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Up\" => return %s.Up\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => return 0.0\n",
						*Input.Indent[3]);
				},
			}},
			{ "FTransform", FCppToVerseConversion{
				.VerseType = "(/Verse.org/SpatialMath:)transform",
				.DefaultValue = "(/Verse.org/SpatialMath:)transform{}",
				.SetterAccessorOverride = [&](const FVariableWriterContext& Context) -> void
				{
					// SetMyParam<private>(:accessor, NewValue: T)<transacts> : void =
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, NewValue: (/Verse.org/SpatialMath:)transform)<transacts> : void =\n",
						*Input.Indent[1],
						*Context.VariableSetterFunctionName);

					// set MyParamInternal = NewValue
					ClassStringBuilder.AppendFormat("%sset %s = NewValue\n",
						*Input.Indent[2],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%sSetProperty(\"%s\", %s)\n",
						*Input.Indent[2],
						*Context.VariableVerseName,
						*Context.VariableInternalName);
					
					// SetMyParam<private>(:accessor, MemberName: []char, NewValue: any><transacts> : void
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, MemberName: []char, NewValue: any)<transacts> : void =\n",
						*Input.Indent[1],
						*Context.VariableSetterFunctionName);

					ClassStringBuilder.AppendFormat("%scase(MemberName):\n",
						*Input.Indent[2],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Translation\" => set %s.Translation = UnsafeCast(NewValue, (/Verse.org/SpatialMath:)vector3)\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Rotation\" => set %s.Rotation = UnsafeCast(NewValue, (/Verse.org/SpatialMath:)rotation)\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Scale\" => set %s.Scale = UnsafeCast(NewValue, (/Verse.org/SpatialMath:)vector3)\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => {}\n",
						*Input.Indent[3]);

					ClassStringBuilder.AppendFormat("%sSetProperty(\"%s\", %s)\n",
						*Input.Indent[2],
						*Context.VariableVerseName,
						*Context.VariableInternalName);

					// SetMyParam<private>(:accessor, OuterMemberName: []char, InnerMemberName: []char, NewValue: float><transacts> : void
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, OuterMemberName: []char, InnerMemberName: []char, NewValue: float)<transacts> : void =\n",
						*Input.Indent[1],
						*Context.VariableSetterFunctionName);

					ClassStringBuilder.AppendFormat("%sif (OuterMemberName = \"Translation\"):\n",
						*Input.Indent[2],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%scase (InnerMemberName):\n",
						*Input.Indent[3],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Forward\" => set %s.Translation.Forward = NewValue\n",
						*Input.Indent[4],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Up\" => set %s.Translation.Up = NewValue\n",
						*Input.Indent[4],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Left\" => set %s.Translation.Left = NewValue\n",
						*Input.Indent[4],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => {}\n",
						*Input.Indent[4]);

					ClassStringBuilder.AppendFormat("%sif (OuterMemberName = \"Scale\"):\n",
						*Input.Indent[2],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%scase (InnerMemberName):\n",
						*Input.Indent[3],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Forward\" => set %s.Scale.Forward = NewValue\n",
						*Input.Indent[4],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Up\" => set %s.Scale.Up = NewValue\n",
						*Input.Indent[4],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Left\" => set %s.Scale.Left = NewValue\n",
						*Input.Indent[4],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => {}\n",
						*Input.Indent[4]);

					ClassStringBuilder.AppendFormat("%sSetProperty(\"%s\", %s)\n",
						*Input.Indent[2],
						*Context.VariableVerseName,
						*Context.VariableInternalName);
				},
				.GetterAccessorOverride = [&](const FVariableWriterContext& Context) -> void
				{
					// GetMyParam<private>(:accessor)<transacts> : transform =
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor)<transacts> : (/Verse.org/SpatialMath:)transform =\n",
						*Input.Indent[1],
						*Context.VariableGetterFunctionName);

					ClassStringBuilder.AppendFormat("%sreturn %s\n",
						*Input.Indent[2],
						*Context.VariableInternalName);

					// GetMyParam<private>(:accessor, MemberName: []char><transacts> : any
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, MemberName: []char)<transacts> : any =\n",
						*Input.Indent[1],
						*Context.VariableGetterFunctionName);

					ClassStringBuilder.AppendFormat("%scase (MemberName):\n",
						*Input.Indent[2],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Translation\" => return %s.Translation\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Rotation\" => return %s.Rotation\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Scale\" => return %s.Scale\n",
						*Input.Indent[3],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => Err(\"Unknown member name\")\n",
						*Input.Indent[3]);

					//  GetMyParam<private>(:accessor, OuterMemberName: []char, InnerMemberName: []char><transacts> : float
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, OuterMemberName: []char, InnerMemberName: []char)<transacts> : float =\n",
						*Input.Indent[1],
						*Context.VariableGetterFunctionName);

					ClassStringBuilder.AppendFormat("%scase (OuterMemberName):\n",
						*Input.Indent[2],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Translation\" =>\n",
						*Input.Indent[3],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%scase (InnerMemberName):\n",
						*Input.Indent[4],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Forward\" => %s.Translation.Forward\n",
						*Input.Indent[5],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Up\" => %s.Translation.Up\n",
						*Input.Indent[5],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Left\" => %s.Translation.Left\n",
						*Input.Indent[5],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => Err(\"Unknown member name\")\n",
						*Input.Indent[5]);

					ClassStringBuilder.AppendFormat("%s\"Scale\" =>\n",
						*Input.Indent[3],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%scase (InnerMemberName):\n",
						*Input.Indent[4],
						*Context.VariableVerseName);

					ClassStringBuilder.AppendFormat("%s\"Forward\" => %s.Scale.Forward\n",
						*Input.Indent[5],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Up\" => %s.Scale.Up\n",
						*Input.Indent[5],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s\"Left\" => %s.Scale.Left\n",
						*Input.Indent[5],
						*Context.VariableInternalName);

					ClassStringBuilder.AppendFormat("%s_ => Err(\"Unknown member name\")\n",
						*Input.Indent[5]);

					ClassStringBuilder.AppendFormat("%s_ => Err(\"Unknown member name\")\n",
						*Input.Indent[3]);
				},
			}},
		};

		const TArray<FRigVMExternalVariable>& AssetVariables = ControlRigInterface->GetExternalVariables();
		
		for (const FRigVMExternalVariable& AssetVariable : AssetVariables)
		{
			if (!AssetVariable.IsPublic())
			{
				continue;
			}

			if (!UE::Core::FVersePath::IsValidIdent(*AssetVariable.GetName().ToString()))
			{
				UE_LOGF(LogAnimation, Display, "Could not reflect control rig variable %ls of type %ls for asset %ls due to incorrect ident",
					   *AssetVariable.GetName().ToString(),
					   *AssetVariable.GetBaseCPPType().ToString(),
					   *Input.Asset.GetAssetName());

				continue;
			}
			
			if (const FCppToVerseConversion* TypeConversion = VariableTypeConversions.Find(AssetVariable.GetBaseCPPType()))
			{
				const uLang::CUTF8String VariableVerseName = FULangConversionUtils::FNameToULangStr(AssetVariable.GetName());
				const uLang::CUTF8String VariableVerseType = TCHAR_TO_UTF8(*TypeConversion->VerseType);

				const uLang::CUTF8String MangledVariableName = FULangConversionUtils::FStringToULangStr(Verse::Names::VersePropToUEName(FULangConversionUtils::ULangStrToFString(*VariableVerseName), FULangConversionUtils::ULangStrToFString(*VariableVerseName)));

				const uLang::CUTF8String VariableInternalName("%sInternal", MangledVariableName.AsUTF8());
				const uLang::CUTF8String VariableGetterFunctionName("Get%s", MangledVariableName.AsUTF8());
				const uLang::CUTF8String VariableSetterFunctionName("Set%s", MangledVariableName.AsUTF8());
				
				// @editable
				ClassStringBuilder.AppendFormat("\n%s@editable\n",
					*Input.Indent[1]);

				// var MyParam<public><getter(GetMyParam)><setter(SetMyParam)> : T = external{}
				ClassStringBuilder.AppendFormat("%svar %s<public><getter(%s)><setter(%s)> : %s = external{}\n",
					*Input.Indent[1],
					*VariableVerseName,
					*VariableGetterFunctionName,
					*VariableSetterFunctionName,
					*VariableVerseType);

				// @replicated("")
				const uLang::CUTF8String VariableRepNotifyName("OnRep__%s_Changed", *VariableVerseName);
				ClassStringBuilder.AppendFormat("%s@replicated(\"RepNotify=%s\")\n",
					*Input.Indent[1],
					*VariableRepNotifyName);
				
				// var MyParamInternal<private> : T = X
				ClassStringBuilder.AppendFormat("%svar %s<private> : %s = %s\n",
					*Input.Indent[1],
					*VariableInternalName,
					*VariableVerseType,
					TCHAR_TO_UTF8(*TypeConversion->DefaultValue));

				if (TypeConversion->GetterAccessorOverride.IsSet())
				{
					FVariableWriterContext Context;
					Context.AssetVariable = AssetVariable;
					Context.VariableGetterFunctionName = VariableGetterFunctionName;
					Context.VariableSetterFunctionName = VariableSetterFunctionName;
					Context.VariableVerseName = VariableVerseName;
					Context.VariableInternalName = VariableInternalName;

					TypeConversion->GetterAccessorOverride(Context);
				}
				else
				{
					// GetMyParam<private>(:accessor)<transacts> : T =
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor)<transacts> : %s =\n",
						*Input.Indent[1],
						*VariableGetterFunctionName,
						*VariableVerseType);

					ClassStringBuilder.AppendFormat("%sreturn %s\n",
						*Input.Indent[2],
						*VariableInternalName);
				}

				if (TypeConversion->SetterAccessorOverride.IsSet())
				{
					FVariableWriterContext Context;
					Context.AssetVariable = AssetVariable;
					Context.VariableGetterFunctionName = VariableGetterFunctionName;
					Context.VariableSetterFunctionName = VariableSetterFunctionName;
					Context.VariableVerseName = VariableVerseName;
					Context.VariableInternalName = VariableInternalName;

					TypeConversion->SetterAccessorOverride(Context);
				}
				else
				{
					// SetMyParam<private>(:accessor, NewValue: T)<transacts> :void =
					ClassStringBuilder.AppendFormat("%s%s<private>(:accessor, NewValue: %s)<transacts> : void =\n",
						*Input.Indent[1],
						*VariableSetterFunctionName,
						*VariableVerseType);

					// set MyParamInternal = NewValue
					ClassStringBuilder.AppendFormat("%sset %s = NewValue\n",
						*Input.Indent[2],
						*VariableInternalName);

					ClassStringBuilder.AppendFormat("%sSetProperty(\"%s\", %s)\n",
						*Input.Indent[2],
						*VariableVerseName,
						*VariableInternalName);
				}

				// Add Rep Notify
				ClassStringBuilder.AppendFormat("%s%s<private>()<transacts>:void=\n",
					*Input.Indent[1],
					*VariableRepNotifyName);
				
				ClassStringBuilder.AppendFormat("%sSetProperty(\"%s\", %s)\n",
						*Input.Indent[2],
						*VariableVerseName,
						*VariableInternalName);
			}
			else
			{
				UE_LOGF(LogAnimation, Display, "Could not reflect control rig variable %ls of type %ls for asset %ls",
					*AssetVariable.GetName().ToString(),
					*AssetVariable.GetBaseCPPType().ToString(),
					*Input.Asset.GetAssetName());
			}
		}

		if (AssetVariables.Num() > 0)
		{
			ClassStringBuilder.Append("\n");
			Output.UsingPaths.FindOrAdd("/Verse.org/Simulation");
			Output.UsingPaths.FindOrAdd("/Verse.org/SpatialMath");
			Output.UsingPaths.FindOrAdd("/Verse.org/Temporary/EpicGamesRestricted/Network");
			Output.DependencyPackages.FindOrAdd("EpicGamesEngineRestricted/EpicGamesEngineRestricted");
			Output.DependencyPackages.FindOrAdd("VerseSimulationMetadata/VerseSimulationMetadata");
			Output.DependencyPackages.FindOrAdd("VerseSpatialMath/VerseSpatialMath");
			Output.DependencyPackages.FindOrAdd("Verse/Verse");
		}

		Output.UsingPaths.FindOrAdd("/Verse.org/SceneGraph");
		Output.DependencyPackages.FindOrAdd("EntityFramework/Component");
		Output.DependencyPackages.FindOrAdd("EntityFramework/EntitySkeletalAnimation");

		Output.Manifest.Append(ClassStringBuilder);
	}

	void FControlRigReflection::AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
	{
		Output.AddRedirectorAliasFragment();
	}

#endif//WITH_VERSE_COMPILER

} // namespace verse::ControlRigReflection