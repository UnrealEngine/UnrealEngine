// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StandardActions/MetaSoundTemplate/SubsonicAction_MetaSoundTemplate.h"

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "IAudioParameterInterfaceRegistry.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataReference.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundSource.h"
#include "MetasoundTrigger.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "StandardDataStores/SubsonicMetaSoundTemplateDataStore.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicHandles.h"
#include "SubsonicValidation.h"

#if WITH_EDITOR
#include "DocumentTemplates/MetasoundFrontendPresetTemplate.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

#if WITH_EDITOR
namespace UE::Subsonic::MetaSoundTemplatePrivate
{
	bool SupportsMetaSoundSource(const TInstancedStruct<FMetaSoundFrontendDocumentTemplate>& InTemplate)
	{
		if (InTemplate.GetScriptStruct() == FMetaSoundFrontendPresetTemplate::StaticStruct())
		{
			return false;
		}

		const TArray<TSoftClassPtr<UObject>>& MetaSoundClasses = InTemplate.Get().GetEditorOptions().MetaSoundClasses;
		return MetaSoundClasses.IsEmpty() || MetaSoundClasses.Contains(TSoftClassPtr<UObject>(UMetaSoundSource::StaticClass()));
	}

	// Mirrors the literal type mapping of FGeneratorSourceContext::GetAvailableParameters.
	bool FindBagType(Metasound::ELiteralType InLiteralType, EPropertyBagContainerType& OutContainerType, EPropertyBagPropertyType& OutValueType)
	{
		using namespace Metasound;

		OutContainerType = EPropertyBagContainerType::None;
		switch (InLiteralType)
		{
			case ELiteralType::Boolean: OutValueType = EPropertyBagPropertyType::Bool; return true;
			case ELiteralType::Integer: OutValueType = EPropertyBagPropertyType::Int32; return true;
			case ELiteralType::Float: OutValueType = EPropertyBagPropertyType::Float; return true;
			case ELiteralType::String: OutValueType = EPropertyBagPropertyType::String; return true;
			case ELiteralType::UObjectProxy: OutValueType = EPropertyBagPropertyType::Object; return true;
			default: break;
		}

		OutContainerType = EPropertyBagContainerType::Array;
		switch (InLiteralType)
		{
			case ELiteralType::BooleanArray: OutValueType = EPropertyBagPropertyType::Bool; return true;
			case ELiteralType::IntegerArray: OutValueType = EPropertyBagPropertyType::Int32; return true;
			case ELiteralType::FloatArray: OutValueType = EPropertyBagPropertyType::Float; return true;
			case ELiteralType::StringArray: OutValueType = EPropertyBagPropertyType::String; return true;
			case ELiteralType::UObjectProxyArray: OutValueType = EPropertyBagPropertyType::Object; return true;
			default: return false;
		}
	}

	bool MakeAvailableParameter(FName InName, FName InDataType, const FAudioParameter& InDefault, int32 InSortOrder, FAvailableSourceParameter& OutParameter)
	{
		using namespace Metasound::Frontend;

		FDataTypeRegistryInfo DataTypeInfo;
		if (InDataType == Metasound::GetMetasoundDataTypeName<Metasound::FTrigger>() || !IDataTypeRegistry::Get().GetDataTypeInfo(InDataType, DataTypeInfo))
		{
			return false;
		}

		EPropertyBagContainerType ContainerType = EPropertyBagContainerType::None;
		EPropertyBagPropertyType ValueType = EPropertyBagPropertyType::None;
		if (!FindBagType(DataTypeInfo.PreferredLiteralType, ContainerType, ValueType))
		{
			return false;
		}

		const UObject* ValueClass = nullptr;
		FName ObjectDataType;
		if (ValueType == EPropertyBagPropertyType::Object)
		{
			ObjectDataType = ContainerType == EPropertyBagContainerType::Array ? Metasound::CreateElementTypeNameFromArrayTypeName(InDataType) : InDataType;
			FDataTypeRegistryInfo ObjectDataTypeInfo;
			const bool bHasClass = IDataTypeRegistry::Get().GetDataTypeInfo(ObjectDataType, ObjectDataTypeInfo) && ObjectDataTypeInfo.ProxyGeneratorClass;
			ValueClass = bHasClass ? ObjectDataTypeInfo.ProxyGeneratorClass : UObject::StaticClass();
		}

		FName Namespace;
		FName LeafName;
		Audio::FParameterPath::SplitName(InName, Namespace, LeafName);

		OutParameter.Info.ParameterName = InName;
		OutParameter.Info.ObjectDataType = ObjectDataType;
		OutParameter.Info.ParameterGroup = Namespace;
		OutParameter.Info.DisplayName = FText::FromName(LeafName);
		OutParameter.Info.SortOrderIndex = InSortOrder;
		OutParameter.InitValue = InDefault;
		OutParameter.InitValue.ParamName = InName;
		OutParameter.BagDesc = FPropertyBagPropertyDesc(FInstancedPropertyBag::SanitizePropertyName(InName), ContainerType, ValueType, ValueClass);
		OutParameter.DataType = InDataType;
		return true;
	}

	// Graph inputs the engine sets through the MetaSound's interfaces, e.g. UE.Source.StartTime.
	TSet<FName> GetInterfaceInputNames(const USoundBase& InSound)
	{
		TSet<FName> Names;
		Audio::IAudioParameterInterfaceRegistry::Get().IterateInterfaces([&InSound, &Names](Audio::FParameterInterfacePtr InInterface)
		{
			if (InSound.ImplementsParameterInterface(InInterface))
			{
				for (const Audio::FParameterInterface::FInput& Input : InInterface->GetInputs())
				{
					Names.Add(Input.InitValue.ParamName);
				}
			}
		});
		return Names;
	}
} // namespace UE::Subsonic::MetaSoundTemplatePrivate
#endif // WITH_EDITOR

namespace UE::Subsonic
{
	void FSubsonicEventAction_MetaSoundTemplatePlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventAction_MetaSoundTemplatePlay::Execute);

		if (USubsonicMetaSoundTemplateDataStore* DataStore = FindDeviceSubsystem<USubsonicMetaSoundTemplateDataStore>(Core::FExecutorScopeKey(InExecutor)))
		{
			const FGeneratorSourceParameterStore Parameters = ResolveParameter<FGeneratorSourceParameterStore>(InContext, GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_MetaSoundTemplatePlay, SourceParameters));
			DataStore->Play(InExecutor, InHandle, *this, Parameters);
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_MetaSoundTemplatePlay::GetDisplayInfo() const
	{
		if (const UScriptStruct* TemplateStruct = Template.GetScriptStruct())
		{
			return TemplateStruct->GetDisplayNameText();
		}

		return Super::GetDisplayInfo();
	}

	const FSlateBrush* FSubsonicEventAction_MetaSoundTemplatePlay::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Speaker");
		}

		return Super::GetEditorIcon();
	}

	void FSubsonicEventAction_MetaSoundTemplatePlay::IsDataValid(const Core::FSubsonicEventCollectionDefinition& /*Definition*/, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace Subsonic::Core::Validation;

		if (!Template.IsValid())
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "MetaSoundTemplatePlay_NoTemplate", "Play MetaSound Template action has no 'Template' assigned; it will not produce audio."),
				.ProducerId = "ActionConfig"
			});
		}
		else if (!MetaSoundTemplatePrivate::SupportsMetaSoundSource(Template))
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Warning,
				.Message = FText::Format(NSLOCTEXT("SubsonicEngine", "MetaSoundTemplatePlay_UnsupportedTemplate", "Template '{0}' does not build MetaSound Sources; it will not produce audio."), Template.GetScriptStruct()->GetDisplayNameText()),
				.ProducerId = "ActionConfig"
			});
		}
	}

	bool FSubsonicEventAction_MetaSoundTemplatePlay::OnPostEditChange(const Core::FActionHandle& InHandle, bool bInIsInteractive, UObject* /*InOuter*/)
	{
		bool bRowsChanged = false;
		if (!bInIsInteractive && !(SyncedTemplate == Template))
		{
			bRowsChanged = UpdateFromTemplate();
			SyncedTemplate = Template;
		}

		if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
		{
			DeviceManager->IterateOverAllDevices([this, &InHandle](Audio::FDeviceId, FAudioDevice* InDevice)
			{
				if (USubsonicMetaSoundTemplateDataStore* DataStore = InDevice ? InDevice->GetSubsystem<USubsonicMetaSoundTemplateDataStore>() : nullptr)
				{
					DataStore->UpdatePlayingSounds(InHandle, *this);
				}
			});
		}

		return bRowsChanged;
	}
#endif // WITH_EDITOR

	FName FSubsonicEventAction_MetaSoundTemplatePlay::ResolveSoundName(FName InEventName) const
	{
		if (!SoundName.IsNone())
		{
			return SoundName;
		}

		const FName HandleName = GetHandleName();
		return !HandleName.IsNone() ? HandleName : InEventName;
	}

	FName FSubsonicEventAction_MetaSoundTemplatePlay::GetHandleName() const
	{
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_MetaSoundTemplatePlay, Handle);
		return GetAudioHandleName(HandlePath);
	}

#if WITH_EDITOR
	bool FSubsonicEventAction_MetaSoundTemplatePlay::UpdateFromTemplate()
	{
		using namespace MetaSoundTemplatePrivate;

		const UPropertyBag* PreviousBagStruct = SourceParameters.GetConstParameters().GetPropertyBagStruct();
		bool bTemplateReplaced = false;
		TMap<FName, FAvailableSourceParameter> Available;

		if (Template.IsValid())
		{
			UMetaSoundSourceBuilder* Builder = SupportsMetaSoundSource(Template) ? CreateTemplateBuilder("SubsonicMetaSoundTemplatePreview", Template) : nullptr;
			if (!Builder)
			{
				return false;
			}

			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			TInstancedStruct<FMetaSoundFrontendDocumentTemplate> ConfiguredTemplate = Builder->GetDocumentTemplate(Result);
			if (Result == EMetaSoundBuilderResult::Succeeded && ConfiguredTemplate.GetScriptStruct() == Template.GetScriptStruct() && !(ConfiguredTemplate == Template))
			{
				Template = MoveTemp(ConfiguredTemplate);
				bTemplateReplaced = true;
			}

			UMetaSoundSource& MetaSound = Builder->GetBuilder().CastDocumentObjectChecked<UMetaSoundSource>();
			MetaSound.InitResources();
			TArray<FAudioParameter> Defaults;
			static_cast<const USoundBase&>(MetaSound).GetAllDefaultParameters(Defaults);
			const TSet<FName> InterfaceInputNames = GetInterfaceInputNames(MetaSound);

			const FMetasoundFrontendDocument& Document = Builder->GetConstBuilder().GetConstDocumentChecked();
			for (const FMetasoundFrontendClassInput& Input : Document.RootGraph.GetDefaultInterface().Inputs)
			{
				if (InterfaceInputNames.Contains(Input.Name))
				{
					continue;
				}

				const FAudioParameter* Default = Defaults.FindByPredicate([&Input](const FAudioParameter& InParameter) { return InParameter.ParamName == Input.Name; });
				FAvailableSourceParameter Parameter;
				if (MakeAvailableParameter(Input.Name, Input.TypeName, Default ? *Default : FAudioParameter(), Available.Num(), Parameter))
				{
					Available.Add(Parameter.BagDesc.Name, MoveTemp(Parameter));
				}
			}
		}

		SourceParameters.RemoveStaleParameters(Available);
		for (const TPair<FName, FAvailableSourceParameter>& Pair : Available)
		{
			if (!SourceParameters.HasParameter(Pair.Key))
			{
				SourceParameters.AddParameter(Pair.Value.Info.ParameterName, Pair.Value.Info, Pair.Value.BagDesc, Pair.Value.InitValue);
			}
		}

		return bTemplateReplaced || SourceParameters.GetConstParameters().GetPropertyBagStruct() != PreviousBagStruct;
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_MetaSoundTemplateStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventAction_MetaSoundTemplateStop::Execute);

		// With no handle the action addresses nothing: NAME_None would key one sound that every such action shares.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_MetaSoundTemplateStop, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::FindActiveSound(Core::FExecutorScopeKey(InExecutor), HandleName))
		{
			ActiveSound->Stop();
		}
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_MetaSoundTemplateStop::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Stop.Action");
		}

		return Super::GetEditorIcon();
	}
#endif // WITH_EDITOR

	namespace MetaSoundTemplatePrivate
	{
		UMetaSoundSourceBuilder* CreateTemplateBuilder(FName InSoundName, const TInstancedStruct<FMetaSoundFrontendDocumentTemplate>& InTemplate)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MetaSoundTemplatePrivate::CreateTemplateBuilder);

			FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
			FMetaSoundBuilderNodeInputHandle OnFinishedInput;
			TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(InSoundName, OnPlayOutput, OnFinishedInput, AudioOutInputs, Result);
			if (Result != EMetaSoundBuilderResult::Succeeded || !Builder)
			{
				UE_LOGF(LogSubsonic, Error, "Failed to create a MetaSound builder for MetaSound Template '%ls'.", *InSoundName.ToString());
				return nullptr;
			}

			// Gives the transient MetaSound a readable name in Audio Insights.
			UMetaSoundSource& MetaSound = Builder->GetBuilder().CastDocumentObjectChecked<UMetaSoundSource>();
			MetaSound.Rename(*MakeUniqueObjectName(MetaSound.GetOuter(), MetaSound.GetClass(), InSoundName).ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);

			FMetaSoundFrontendDocumentBuilder& DocumentBuilder = Builder->GetBuilder();
			DocumentBuilder.SetTemplate(InTemplate);
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const bool bConfigured = DocumentBuilder.ConfigureDocument();
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			if (!bConfigured)
			{
				UE_LOGF(LogSubsonic, Warning, "MetaSound Template '%ls' failed to configure its MetaSound and will not play.", *InSoundName.ToString());
				return nullptr;
			}

			return Builder;
		}
	} // namespace MetaSoundTemplatePrivate
} // namespace UE::Subsonic
