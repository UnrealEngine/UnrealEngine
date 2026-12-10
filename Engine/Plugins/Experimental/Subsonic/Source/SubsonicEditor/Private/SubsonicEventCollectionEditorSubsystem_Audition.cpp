// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionEditorSubsystem.h"
#include "SubsonicEventCollectionEditorSubsystemPrivate.h"

#include "AudioEditorScriptingUtils.h"
#include "Editor.h"
#include "Misc/Char.h"
#include "Misc/StringOutputDevice.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditor.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "SubsonicEventCollectionEditorSubsystem"

namespace UE::Subsonic::EventCollectionEditorSubsystemAuditionPrivate
{
	using namespace EventCollectionEditorSubsystemPrivate;

	// The Event Collection Editor open on Collection, or null.
	Editor::FEventCollectionEditor* FindOpenEditor(const USubsonicEventCollection& Collection)
	{
		UAssetEditorSubsystem* AssetEditors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!AssetEditors)
		{
			return nullptr;
		}

		IAssetEditorInstance* Instance = AssetEditors->FindEditorForAsset(const_cast<USubsonicEventCollection*>(&Collection), false /* bFocusIfOpen */);
		const bool bIsCollectionEditor = Instance && Instance->GetEditorName() == Editor::FEventCollectionEditor::EditorName;
		if (!bIsCollectionEditor)
		{
			return nullptr;
		}
		return static_cast<Editor::FEventCollectionEditor*>(Instance);
	}

	void RaiseNoDeviceError(const TCHAR* FunctionName, const USubsonicEventCollection& Collection)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("the Event Collection Editor of '%s' couldn't start its audition, as its preview scene has no audio device (as under -nosound); check the audio device and try again"),
			*ToDisplayPath(&Collection)));
	}

	// Value as plain decimal text with nine significant digits, as the float importer reads no exponent.
	FString FormatFloatForImport(float Value)
	{
		const float Magnitude = FMath::Abs(Value);
		const int32 Exponent = Magnitude > 0.0f ? FMath::FloorToInt32(FMath::LogX(10.0f, Magnitude)) : 0;
		const int32 Precision = FMath::Clamp(8 - Exponent, 0, 45);
		return FString::Printf(TEXT("%.*f"), Precision, Value);
	}

	// The parameter the audition executor writes for Name: the first store, the collection's own then its ancestors', that
	// holds it public (see CollectionUtilities::HoldsPublicCollectionParameter). A private one that shadows it is passed over.
	const FPropertyBagPropertyDesc* FindPublicCollectionParameter(const Core::FSubsonicEventCollectionDefinition& Definition, FName BagName)
	{
		if (Core::CollectionUtilities::HoldsPublicParameter(Definition.GetParameters(), BagName))
		{
			return Definition.GetParameters().FindPropertyDescByName(BagName);
		}

		for (const Core::FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
		{
			if (Core::CollectionUtilities::HoldsPublicParameter(Ancestor->GetParameters(), BagName))
			{
				return Ancestor->GetParameters().FindPropertyDescByName(BagName);
			}
		}
		return nullptr;
	}

	enum class EAuditionValueKind : uint8
	{
		Float,
		Int,
		Bool,
		Text
	};

	// The editor whose audition the script started, raising when there is none, when it was closed, or, with
	// bRequireRunning, when its audition stopped.
	Editor::FEventCollectionEditor* FindAuditionEditor(const TCHAR* FunctionName, const TWeakObjectPtr<USubsonicEventCollection>& AuditionedCollection, bool bRequireRunning)
	{
		const USubsonicEventCollection* Collection = AuditionedCollection.Get();
		if (!Collection)
		{
			RaiseError(FunctionName, TEXT("no audition was started; open the collection's Event Collection Editor and call StartAudition with it first"));
			return nullptr;
		}

		Editor::FEventCollectionEditor* EventCollectionEditor = FindOpenEditor(*Collection);
		if (!EventCollectionEditor)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("the Event Collection Editor of '%s' was closed, which stops its audition; open it with AssetEditorSubsystem and call StartAudition again"),
				*ToDisplayPath(Collection)));
			return nullptr;
		}

		if (bRequireRunning && !EventCollectionEditor->IsAuditioning())
		{
			RaiseError(FunctionName, FString::Printf(TEXT("the audition of '%s' isn't running, as its editor stopped it; call StartAudition again"), *ToDisplayPath(Collection)));
			return nullptr;
		}
		return EventCollectionEditor;
	}

	// Writes ValueText, read as a value of Kind, into the audition executor's store for the public collection parameter Name.
	void SetAuditionOverride(const TCHAR* FunctionName, const TWeakObjectPtr<USubsonicEventCollection>& AuditionedCollection, FName Name, const FString& ValueText, EAuditionValueKind Kind)
	{
		if (Name.IsNone())
		{
			RaiseError(FunctionName, TEXT("Name must not be None"));
			return;
		}

		Editor::FEventCollectionEditor* EventCollectionEditor = FindAuditionEditor(FunctionName, AuditionedCollection, true /* bRequireRunning */);
		USubsonicEventCollectionExecutor* Executor = EventCollectionEditor ? EventCollectionEditor->GetAuditionExecutor() : nullptr;
		const USubsonicEventCollection* Collection = AuditionedCollection.Get();
		if (!Executor || !Collection)
		{
			return;
		}

		const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
		const FName BagName = FInstancedPropertyBag::SanitizePropertyName(Name);
		const FSubsonicParameterStore* SourceStore = nullptr;
		const FPropertyBagPropertyDesc* EffectiveDesc = Definition.FindEffectiveCollectionParameterDesc(BagName, SourceStore);
		if (!EffectiveDesc)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no collection parameter named '%s'; an audition overrides only the collection's own and inherited parameters (see Parameters in DescribeEventCollection)"),
				*ToDisplayPath(Collection), *Name.ToString()));
			return;
		}

		if (Core::DataStoreNames::GetAudioHandleType(*EffectiveDesc))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' is an audio handle, not a parameter an audition overrides"), *Name.ToString()));
			return;
		}

		// The executor writes the public parameter of the name, a public ancestor's past a private local one that shadows it,
		// and drops a write no level holds as public.
		const FPropertyBagPropertyDesc* Desc = FindPublicCollectionParameter(Definition, BagName);
		if (!Desc || !Desc->CachedProperty)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("parameter '%s' of '%s' is private, and an audition overrides only public collection parameters; call SetParameterPublic first"),
				*Name.ToString(), *ToDisplayPath(Collection)));
			return;
		}

		const bool bIsSingleValue = Desc->ContainerTypes.IsEmpty();
		const EPropertyBagPropertyType ValueType = Desc->ValueType;
		bool bCanSet = bIsSingleValue;
		const TCHAR* KindName = TEXT("text");
		switch (Kind)
		{
			case EAuditionValueKind::Float:
				bCanSet = bCanSet && (ValueType == EPropertyBagPropertyType::Float || ValueType == EPropertyBagPropertyType::Double);
				KindName = TEXT("float");
				break;
			case EAuditionValueKind::Int:
				bCanSet = bCanSet && (ValueType == EPropertyBagPropertyType::Int32 || ValueType == EPropertyBagPropertyType::Int64);
				KindName = TEXT("int");
				break;
			case EAuditionValueKind::Bool:
				bCanSet = bCanSet && ValueType == EPropertyBagPropertyType::Bool;
				KindName = TEXT("bool");
				break;
			case EAuditionValueKind::Text:
				break;
		}

		if (!bCanSet)
		{
			const UObject* ValueTypeObject = Desc->ValueTypeObject;
			const FString TypeName = ValueTypeObject ? ValueTypeObject->GetName() : UEnum::GetDisplayValueAsText(ValueType).ToString();
			const FString Hint = bIsSingleValue
				? FString(TEXT("call the SetAudition function of its type, or SetAuditionParameter with its value as text"))
				: FString(TEXT("an audition overrides single values only"));
			RaiseError(FunctionName, FString::Printf(TEXT("parameter '%s' of '%s' is of type %s%s, which a %s value can't set; %s"),
				*Name.ToString(), *ToDisplayPath(Collection), *TypeName, bIsSingleValue ? TEXT("") : TEXT(" array or set"), KindName, *Hint));
			return;
		}

		// Imported into a store of the one parameter the executor overlays.
		FInstancedPropertyBag Bag;
		Bag.AddProperties({ *Desc });
		const FPropertyBagPropertyDesc* BagDesc = Bag.FindPropertyDescByName(Desc->Name);
		uint8* BagMemory = Bag.GetMutableValue().GetMemory();
		if (!BagDesc || !BagDesc->CachedProperty || !BagMemory)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("failed to set parameter '%s' of '%s'; see LogSubsonic in the output log"), *Name.ToString(), *ToDisplayPath(Collection)));
			return;
		}

		void* Value = BagDesc->CachedProperty->ContainerPtrToValuePtr<void>(BagMemory);
		FStringOutputDevice ImportErrors;
		const TCHAR* ValueEnd = BagDesc->CachedProperty->ImportText_Direct(*ValueText, Value, nullptr, PPF_None, &ImportErrors);
		while (ValueEnd && FChar::IsWhitespace(*ValueEnd))
		{
			++ValueEnd;
		}
		if (!ValueEnd || *ValueEnd != TEXT('\0'))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' is not a valid %s for parameter '%s'; use the format DescribeEventCollection exports. %s"),
				*ValueText, *BagDesc->CachedProperty->GetCPPType(), *Name.ToString(), *ImportErrors));
			return;
		}

		// A sound container keeps only what its mode plays.
		ConformSoundContainerValue(*BagDesc->CachedProperty, Value);

		if (!ValidateReferencedAssetsReadable(FunctionName, *BagDesc->CachedProperty, Value, nullptr, Name.ToString()))
		{
			return;
		}

		FSubsonicParameterStore Store;
		Store.MergeFrom(Bag);
		if (!Executor->SetParameters(MoveTemp(Store), ESubsonicParameterSetMode::Merge))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("failed to set parameter '%s' of '%s'; see LogSubsonic in the output log"), *Name.ToString(), *ToDisplayPath(Collection)));
			return;
		}
		UE_LOGF(LogSubsonic, Log, "Subsonic: a script set parameter '%ls' in the audition of '%ls'.", *Desc->Name.ToString(), *Collection->GetPathName());
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemAuditionPrivate

namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate
{
	void PushActionToOpenAudition(const USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle)
	{
		Editor::FEventCollectionEditor* EventCollectionEditor = EventCollectionEditorSubsystemAuditionPrivate::FindOpenEditor(Collection);
		if (EventCollectionEditor && EventCollectionEditor->IsAuditioning())
		{
			EventCollectionEditor->PushActionParametersToAudition(ActionHandle);
		}
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate

namespace UE::Subsonic
{
	void USubsonicEventCollectionEditorSubsystem::StartAudition(USubsonicEventCollection* Collection)
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		if (!ValidateCollection(TEXT("StartAudition"), Collection, EAssetAccess::Read))
		{
			return;
		}

		Editor::FEventCollectionEditor* EventCollectionEditor = FindOpenEditor(*Collection);
		if (!EventCollectionEditor)
		{
			RaiseError(TEXT("StartAudition"), FString::Printf(TEXT("no Event Collection Editor is open for '%s'; open one with AssetEditorSubsystem first, as in unreal.get_editor_subsystem(unreal.AssetEditorSubsystem).open_editor_for_assets([collection])"),
				*ToDisplayPath(Collection)));
			return;
		}

		// A running audition keeps running.
		AuditionedCollection = Collection;
		EventCollectionEditor->StartAudition();
		if (!EventCollectionEditor->IsAuditioning())
		{
			RaiseNoDeviceError(TEXT("StartAudition"), *Collection);
			return;
		}
		UE_LOGF(LogSubsonic, Display, "Subsonic: a script started the audition of '%ls' in its Event Collection Editor.", *Collection->GetPathName());
	}

	void USubsonicEventCollectionEditorSubsystem::StopAudition()
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		// The audition is forgotten either way, so later calls ask for a start.
		const USubsonicEventCollection* Collection = AuditionedCollection.Get();
		AuditionedCollection.Reset();
		Editor::FEventCollectionEditor* EventCollectionEditor = Collection ? FindOpenEditor(*Collection) : nullptr;
		if (!EventCollectionEditor || !EventCollectionEditor->IsAuditioning())
		{
			return;
		}

		EventCollectionEditor->StopAudition();
		UE_LOGF(LogSubsonic, Display, "Subsonic: a script stopped the audition of '%ls'.", *Collection->GetPathName());
	}

	bool USubsonicEventCollectionEditorSubsystem::IsAuditioning()
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		const USubsonicEventCollection* Collection = AuditionedCollection.Get();
		const Editor::FEventCollectionEditor* EventCollectionEditor = Collection ? FindOpenEditor(*Collection) : nullptr;
		return EventCollectionEditor && EventCollectionEditor->IsAuditioning();
	}

	void USubsonicEventCollectionEditorSubsystem::FireAuditionEvent(FName EventName)
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		Editor::FEventCollectionEditor* EventCollectionEditor = FindAuditionEditor(TEXT("FireAuditionEvent"), AuditionedCollection, false /* bRequireRunning */);
		const USubsonicEventCollection* Collection = AuditionedCollection.Get();
		if (!EventCollectionEditor || !Collection)
		{
			return;
		}

		const Core::FSubsonicEvent* Event = Collection->GetDefinition().FindEffectiveEvent(EventName);
		if (!Event)
		{
			RaiseMissingEventError(TEXT("FireAuditionEvent"), *Collection, EventName);
			return;
		}

		if (Event->GetAccess() != ESubsonicMemberAccess::Public)
		{
			RaiseError(TEXT("FireAuditionEvent"), FString::Printf(TEXT("event '%s' of '%s' is private, so only the collection's own actions run it; call SetEventPublic to audition it"),
				*EventName.ToString(), *ToDisplayPath(Collection)));
			return;
		}

		// Starts the audition without its auto-audition events when none runs.
		EventCollectionEditor->ExecutePreviewEvent(MakeEventHandle(*Collection, EventName));
		if (!EventCollectionEditor->IsAuditioning())
		{
			RaiseNoDeviceError(TEXT("FireAuditionEvent"), *Collection);
			return;
		}
		UE_LOGF(LogSubsonic, Display, "Subsonic: a script fired event '%ls' in the audition of '%ls'.", *EventName.ToString(), *Collection->GetPathName());
	}

	void USubsonicEventCollectionEditorSubsystem::SetAuditionFloatParameter(FName Name, float Value)
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		if (!FMath::IsFinite(Value))
		{
			RaiseError(TEXT("SetAuditionFloatParameter"), FString::Printf(TEXT("Value must be a finite number, got %g"), Value));
			return;
		}
		SetAuditionOverride(TEXT("SetAuditionFloatParameter"), AuditionedCollection, Name, FormatFloatForImport(Value), EAuditionValueKind::Float);
	}

	void USubsonicEventCollectionEditorSubsystem::SetAuditionIntParameter(FName Name, int32 Value)
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		SetAuditionOverride(TEXT("SetAuditionIntParameter"), AuditionedCollection, Name, FString::FromInt(Value), EAuditionValueKind::Int);
	}

	void USubsonicEventCollectionEditorSubsystem::SetAuditionBoolParameter(FName Name, bool bValue)
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		SetAuditionOverride(TEXT("SetAuditionBoolParameter"), AuditionedCollection, Name, bValue ? TEXT("True") : TEXT("False"), EAuditionValueKind::Bool);
	}

	void USubsonicEventCollectionEditorSubsystem::SetAuditionParameter(FName Name, const FString& ValueText)
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		SetAuditionOverride(TEXT("SetAuditionParameter"), AuditionedCollection, Name, ValueText, EAuditionValueKind::Text);
	}

	void USubsonicEventCollectionEditorSubsystem::ClearAuditionParameter(FName Name)
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		if (Name.IsNone())
		{
			RaiseError(TEXT("ClearAuditionParameter"), TEXT("Name must not be None"));
			return;
		}

		Editor::FEventCollectionEditor* EventCollectionEditor = FindAuditionEditor(TEXT("ClearAuditionParameter"), AuditionedCollection, true /* bRequireRunning */);
		USubsonicEventCollectionExecutor* Executor = EventCollectionEditor ? EventCollectionEditor->GetAuditionExecutor() : nullptr;
		if (!Executor)
		{
			return;
		}

		const FName BagName = FInstancedPropertyBag::SanitizePropertyName(Name);
		const FSubsonicParameterStore& Overrides = Executor->GetExecutor().GetParameters();
		const bool bIsOverridden = Overrides.HasParameter(BagName);
		if (!bIsOverridden)
		{
			RaiseError(TEXT("ClearAuditionParameter"), FString::Printf(TEXT("the audition doesn't override parameter '%s'; set it with a SetAudition function first"), *Name.ToString()));
			return;
		}

		Executor->ClearParameter(BagName);
	}

	void USubsonicEventCollectionEditorSubsystem::ClearAuditionParameters()
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		Editor::FEventCollectionEditor* EventCollectionEditor = FindAuditionEditor(TEXT("ClearAuditionParameters"), AuditionedCollection, true /* bRequireRunning */);
		USubsonicEventCollectionExecutor* Executor = EventCollectionEditor ? EventCollectionEditor->GetAuditionExecutor() : nullptr;
		if (Executor)
		{
			Executor->ClearAllParameters();
		}
	}

	TMap<FName, FString> USubsonicEventCollectionEditorSubsystem::GetAuditionParameters()
	{
		using namespace EventCollectionEditorSubsystemAuditionPrivate;

		TMap<FName, FString> Overrides;
		Editor::FEventCollectionEditor* EventCollectionEditor = FindAuditionEditor(TEXT("GetAuditionParameters"), AuditionedCollection, true /* bRequireRunning */);
		const USubsonicEventCollectionExecutor* Executor = EventCollectionEditor ? EventCollectionEditor->GetAuditionExecutor() : nullptr;
		if (!Executor)
		{
			return Overrides;
		}

		const FInstancedPropertyBag& Bag = Executor->GetExecutor().GetParameters().GetConstParameters();
		const uint8* BagMemory = Bag.GetValue().GetMemory();
		const UPropertyBag* BagStruct = Bag.GetPropertyBagStruct();
		if (!BagMemory || !BagStruct)
		{
			return Overrides;
		}

		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			if (!Desc.CachedProperty)
			{
				continue;
			}

			FString ValueText;
			const void* Value = Desc.CachedProperty->ContainerPtrToValuePtr<void>(BagMemory);
			Desc.CachedProperty->ExportTextItem_Direct(ValueText, Value, Value, nullptr, PPF_None);
			Overrides.Add(Desc.Name, MoveTemp(ValueText));
		}
		return Overrides;
	}

	void USubsonicEventCollectionEditorSubsystem::SetEventAutoAudition(USubsonicEventCollection* Collection, FName EventName, bool bAutoAudition)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		const TCHAR* FunctionName = TEXT("SetEventAutoAudition");
		if (!ValidateCollection(FunctionName, Collection, EAssetAccess::Write) || !ValidateEventName(FunctionName, TEXT("EventName"), EventName))
		{
			return;
		}

		const Core::FSubsonicEvent* Event = Collection->GetDefinition().FindEffectiveEvent(EventName);
		if (!Event)
		{
			RaiseMissingEventError(FunctionName, *Collection, EventName);
			return;
		}

		// Only a public event auto-auditions; GetAutoAudition reads false for a private one.
		if (Event->GetAccess() != ESubsonicMemberAccess::Public)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("event '%s' of '%s' is private, and only public events can auto-audition; call SetEventPublic first"),
				*EventName.ToString(), *ToDisplayPath(Collection)));
			return;
		}

		const bool bCurrentAutoAudition = Collection->GetDefinition().GetAutoAudition(EventName);
		if (bCurrentAutoAudition == bAutoAudition)
		{
			return;
		}

		UE_LOGF(LogSubsonic, Log, "Subsonic: set auto-audition of event '%ls' in '%ls' to %ls.", *EventName.ToString(), *Collection->GetPathName(), bAutoAudition ? TEXT("on") : TEXT("off"));
		TransactCollection(*Collection, LOCTEXT("ToggleAutoAudition", "Toggle event auto audition"), [EventName, bAutoAudition](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Definition.SetAutoAudition(EventName, bAutoAudition);
		});
	}

	bool USubsonicEventCollectionEditorSubsystem::GetEventAutoAudition(USubsonicEventCollection* Collection, FName EventName)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		const TCHAR* FunctionName = TEXT("GetEventAutoAudition");
		if (!ValidateCollection(FunctionName, Collection, EAssetAccess::Read) || !ValidateEventName(FunctionName, TEXT("EventName"), EventName))
		{
			return false;
		}

		const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
		if (!Definition.FindEffectiveEvent(EventName))
		{
			RaiseMissingEventError(FunctionName, *Collection, EventName);
			return false;
		}

		return Definition.GetAutoAudition(EventName);
	}

	void USubsonicEventCollectionEditorSubsystem::SetBrowserPreviewEvent(USubsonicEventCollection* Collection, FName EventName)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		if (!ValidateCollection(TEXT("SetBrowserPreviewEvent"), Collection, EAssetAccess::Write))
		{
			return;
		}

		// Only a public event of the effective set can be previewed.
		const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
		if (!EventName.IsNone() && !Definition.CanBrowserPreviewEvent(EventName))
		{
			if (!Definition.FindEffectiveEvent(EventName))
			{
				RaiseMissingEventError(TEXT("SetBrowserPreviewEvent"), *Collection, EventName);
				return;
			}
			RaiseError(TEXT("SetBrowserPreviewEvent"), FString::Printf(TEXT("event '%s' of '%s' is private, and the Content Browser previews only public events; call SetEventPublic first"),
				*EventName.ToString(), *ToDisplayPath(Collection)));
			return;
		}

		Core::FSubsonicBrowserPreviewSettings Settings = Definition.GetBrowserPreviewSettings();
		if (Settings.EventName == EventName)
		{
			return;
		}

		Settings.EventName = EventName;
		TransactCollection(*Collection, LOCTEXT("SetBrowserPreviewEvent", "Set Content Browser preview"), [&Settings](Core::FSubsonicEventCollectionDefinition& MutableDefinition)
		{
			MutableDefinition.SetBrowserPreviewSettings(Settings);
		});
	}

	void USubsonicEventCollectionEditorSubsystem::SetBrowserPreviewTimeout(USubsonicEventCollection* Collection, bool bEnableTimeout, float Seconds)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		if (!ValidateCollection(TEXT("SetBrowserPreviewTimeout"), Collection, EAssetAccess::Write))
		{
			return;
		}

		if (!FMath::IsFinite(Seconds) || Seconds < 0.0f)
		{
			RaiseError(TEXT("SetBrowserPreviewTimeout"), FString::Printf(TEXT("Seconds must be zero or more, got %g"), Seconds));
			return;
		}

		Core::FSubsonicBrowserPreviewSettings Settings = Collection->GetDefinition().GetBrowserPreviewSettings();
		if (Settings.bEnableTimeout == bEnableTimeout && Settings.Timeout == Seconds)
		{
			return;
		}

		Settings.bEnableTimeout = bEnableTimeout;
		Settings.Timeout = Seconds;
		TransactCollection(*Collection, LOCTEXT("SetBrowserPreviewTimeout", "Set Content Browser preview"), [&Settings](Core::FSubsonicEventCollectionDefinition& MutableDefinition)
		{
			MutableDefinition.SetBrowserPreviewSettings(Settings);
		});
	}
} // namespace UE::Subsonic

#undef LOCTEXT_NAMESPACE
