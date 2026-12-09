// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ControlRigModuleKnowledgeProvider.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ControlRigAssetReference.h"
#include "ControlRigKnowledgeAssets.h"
#include "ControlRigRuntimeAsset.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "KnowledgeBaseDerivedData.h"
#include "KnowledgeBaseRegistry.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "Promises/RigPromise.h"
#include "Promises/RigPromiseStore.h"
#include "RigVMCore/RigVMExternalVariable.h"
#include "RigVMPythonUtils.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyElements.h"
#include "Rigs/RigModuleDefines.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Settings/ControlRigSettings.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

using UE::KnowledgeBase::FKnowledgeBaseEntry;
using UE::KnowledgeBase::FKnowledgeBaseRegistry;

namespace UE::ControlRigKnowledgeBase::ModulePrivate
{
	template<typename EnumType>
	FString EnumName(EnumType InValue)
	{
		return StaticEnum<EnumType>()->GetNameStringByValue(static_cast<int64>(InValue));
	}

	/** The connector's key with its module part read from the script's module_name variable, which add_module returned. */
	FString ConnectorKeyPython(const FName& InConnectorName)
	{
		const FRigElementKey Key(*(FRigHierarchyModulePath::ModuleNameSuffix + InConnectorName.ToString()), ERigElementType::Connector);
		return Key.ToPythonString().Replace(TEXT("name='"), TEXT("name=str(module_name) + '"), ESearchCase::CaseSensitive);
	}

	TArray<TSharedPtr<FJsonValue>> DescribeConnectors(const URigHierarchy* InHierarchy)
	{
		TArray<TSharedPtr<FJsonValue>> Connectors;
		if (!InHierarchy)
		{
			return Connectors;
		}
		for (const FRigConnectorElement* Connector : InHierarchy->GetConnectorElements())
		{
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("name"), Connector->GetFName().ToString());
			Object->SetStringField(TEXT("type"), Connector->Settings.Type == EConnectorType::Primary ? TEXT("primary") : TEXT("secondary"));
			Object->SetBoolField(TEXT("optional"), Connector->Settings.bOptional);
			Object->SetBoolField(TEXT("array"), Connector->Settings.bIsArray);
			Object->SetBoolField(TEXT("postConstruction"), Connector->Settings.bPostConstruction);
			Object->SetStringField(TEXT("description"), Connector->Settings.Description);

			TArray<TSharedPtr<FJsonValue>> Rules;
			for (const FRigConnectionRuleStash& Rule : Connector->Settings.Rules)
			{
				const TSharedRef<FJsonObject> RuleObject = MakeShared<FJsonObject>();
				RuleObject->SetStringField(TEXT("rule"), FSoftObjectPath(Rule.ScriptStructPath).GetAssetName());
				RuleObject->SetStringField(TEXT("settings"), Rule.ExportedText);
				Rules.Add(MakeShared<FJsonValueObject>(RuleObject));
			}
			Object->SetArrayField(TEXT("rules"), Rules);
			Connectors.Add(MakeShared<FJsonValueObject>(Object));
		}
		return Connectors;
	}

	/** False when the store was never derived, so an empty list would wrongly read as "promises nothing". */
	bool DescribePromises(const FControlRigAssetStrongReference& InAsset, TArray<TSharedPtr<FJsonValue>>& OutPromises)
	{
		IControlRigRuntimeAssetInterface* RuntimeAsset = Cast<IControlRigRuntimeAssetInterface>(InAsset.Get());
		if (!RuntimeAsset)
		{
			return false;
		}
		// With promises off an edit does not derive again, so a store derived earlier may no longer match the graph.
		const FRigPromiseStore& Store = RuntimeAsset->GetHierarchySettings().PromiseStore;
		if (!UE::ControlRig::Promises::ArePromisesEnabled() || !EnumHasAnyFlags(Store.GetFlags(), ERigPromiseStoreFlags::CRP_Initialized))
		{
			return false;
		}
		for (const TArray<FRigPromise>* PromiseList : { &Store.GetTenablePromises(), &Store.GetUntenablePromises() })
		{
			const bool bGuaranteed = PromiseList == &Store.GetTenablePromises();
			for (const FRigPromise& Promise : *PromiseList)
			{
				const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
				Object->SetStringField(TEXT("label"), Promise.Label.ToString());
				Object->SetBoolField(TEXT("guaranteed"), bGuaranteed);
				Object->SetStringField(TEXT("elementType"), EnumName(Promise.ElementType));
				if (Promise.ControlType.IsSet())
				{
					Object->SetStringField(TEXT("controlType"), EnumName(Promise.ControlType.GetValue()));
				}
				Object->SetNumberField(TEXT("minCount"), Promise.MinCount);
				if (Promise.MaxCount.IsSet())
				{
					Object->SetNumberField(TEXT("maxCount"), Promise.MaxCount.GetValue());
				}
				else
				{
					Object->SetField(TEXT("maxCount"), MakeShared<FJsonValueNull>());
				}
				if (!Promise.Description.IsEmpty())
				{
					Object->SetStringField(TEXT("description"), Promise.Description);
				}
				OutPromises.Add(MakeShared<FJsonValueObject>(Object));
			}
		}
		return true;
	}

	FString DefaultValueText(const FRigVMExternalVariable& InVariable)
	{
		FString Text;
		if (const FProperty* Property = InVariable.GetProperty(); Property && InVariable.GetMemory())
		{
			Property->ExportText_Direct(Text, InVariable.GetMemory(), InVariable.GetMemory(), nullptr, PPF_None);
		}
		return Text;
	}

	const TCHAR* const GuideEntryId = TEXT("guide");

	// Must match the name ControlRigAssetFactory gives the root module it adds.
	const TCHAR* const DefaultRootModuleName = TEXT("Root");

	FKnowledgeBaseEntry MakeGuideEntry(const FSoftObjectPath& InDefaultRootModule)
	{
		// By package, since the setting may name the asset or its generated class; a non-module the factory would refuse.
		const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		TArray<FAssetData> RootAssets;
		if (!InDefaultRootModule.IsNull() && AssetRegistry)
		{
			constexpr bool bIncludeOnlyOnDiskAssets = true;
			AssetRegistry->GetAssetsByPackageName(InDefaultRootModule.GetLongPackageFName(), RootAssets, bIncludeOnlyOnDiskAssets);
		}
		const bool bRootModuleExists = RootAssets.ContainsByPredicate([](const FAssetData& InAsset)
		{
			return UE::ControlRigKnowledgeBase::Assets::ReadControlRigType(InAsset) == EControlRigType::RigModule;
		});
		const FString RootStep = !bRootModuleExists
			? FString(TEXT("The project sets no Control Rig > Default Root Module that exists, so a new modular rig starts empty: add a root module first and connect its primary connector to the root bone."))
			: FString::Printf(TEXT("A new modular rig already holds a module named \"%s\" built from %s (project setting Control Rig > Default Root Module)."
				" Connect its primary connector (type \"primary\" in that module's entry; the key is \"%s/\" and its name) to the root bone; do not add a second root."),
				DefaultRootModuleName, *InDefaultRootModule.ToString(), DefaultRootModuleName);
		const FString Steps[] = {
			TEXT("Create the rig in the current format: asset = unreal.ControlRigAssetFactory.create_new_control_rig_asset(desired_package_path=PATH, modular_rig=True).get_editor_asset()."
				" A controlrig.rigs.python script of a rig still in the legacy format calls ControlRigBlueprintFactory instead; do not copy that line."),
			TEXT("Bring in the skeleton with asset.get_hierarchy_controller().import_bones_from_asset(MESH_PATH, 'None', False, False, True) before connecting anything, since connectors target its bones;"
				" asset.set_preview_mesh(mesh) only sets the preview and imports no bones."),
			RootStep,
			TEXT("Add each module with the line from its entry's \"python\", giving as parent the module whose socket its primary connector will target."),
			TEXT("Connect with the default arguments, connect_connector_to_elements(connector, targets): they check the targets against the connector's rules,"
				" and connecting a primary resolves what it can of the module's other connectors."
				" The controlrig.rigs.python scripts pass False, False, False because they replay a rig already known to be valid; copied, a wrong target connects silently."),
			TEXT("Primary connectors target sockets the parent module creates, and their names exist only once the rig has constructed; a promise label is not necessarily one."
				" Construct with rig = asset.get_debugged_control_rig() or asset.create_control_rig(); rig.request_init(); rig.execute('Construction'), then list rig.get_hierarchy().get_all_keys() of type"
				" unreal.RigElementType.SOCKET. modular_rig_controller.filter_targets_for_connector(connector, candidates) keeps the candidates a connector accepts."),
			TEXT("Before that construction the rig's hierarchy holds no controls or sockets, so count or inspect them only after it."),
			TEXT("Fill what is still open with modular_rig_controller.auto_connect_secondary_connectors(connector_keys, False), get_connectors_for_module(name) listing a module's,"
				" and build the other side of a limb with mirror_module(name, unreal.RigVMMirrorSettings(search_string='_l', replace_string='_r')): the copy comes back connected."),
		};

		TArray<TSharedPtr<FJsonValue>> StepValues;
		for (const FString& Step : Steps)
		{
			StepValues.Add(MakeShared<FJsonValueString>(Step));
		}
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetArrayField(TEXT("steps"), StepValues);

		FKnowledgeBaseEntry Entry;
		Entry.Id = GuideEntryId;
		Entry.Source = GuideEntryId;
		Entry.Summary = TEXT("Read first: how to build a modular rig from these modules with the Python API, and the traps on the way.");
		Entry.Tags.Add(GuideEntryId);
		Entry.Body = UE::ControlRigKnowledgeBase::Assets::JsonObjectToString(Body);
		return Entry;
	}

	const TCHAR* const InterfaceCacheBucket = TEXT("ControlRigModuleInterface");

	// Change whenever DeriveInterface writes different JSON for the same module.
	const FGuid InterfaceCacheVersion(0x8C1E5B3A, 0x6F294D07, 0xA3D8E61B, 0x2B7F05C9);

	/** The interface fields of a module's entry as a JSON object; unset, with OutUnavailable saying why, when the module cannot be read. */
	TOptional<FString> DeriveInterface(const FString& InEntryId, const FString& InModuleName, FString& OutUnavailable, bool& bOutStore)
	{
		using namespace UE::ControlRigKnowledgeBase::Assets;

		if (!IsInGameThread())
		{
			OutUnavailable = TEXT("The interface loads the module asset, which happens on the game thread; read this entry from there.");
			return {};
		}
		const FControlRigAssetStrongReference Asset(FSoftObjectPath(InEntryId).TryLoad());
		if (!Asset.IsValid())
		{
			OutUnavailable = FString::Printf(TEXT("%s did not load as a Control Rig module."), *InEntryId);
			return {};
		}

		const TSharedRef<FJsonObject> Interface = MakeShared<FJsonObject>();
		const URigHierarchy* Hierarchy = Asset.GetDefaultHierarchy();
		Interface->SetArrayField(TEXT("connectors"), DescribeConnectors(Hierarchy));

		TArray<TSharedPtr<FJsonValue>> Promises;
		if (DescribePromises(Asset, Promises))
		{
			Interface->SetArrayField(TEXT("promises"), Promises);
		}
		else
		{
			// Depends on a console variable at load time, not on the asset, so it must not outlive this session.
			bOutStore = false;
			Interface->SetStringField(TEXT("promisesUnknown"), TEXT("ControlRig.Promises.Enable is off, or was when the module loaded, so what it builds is not known."));
		}

		TArray<TSharedPtr<FJsonValue>> Variables;
		for (const FRigVMExternalVariable& Variable : Asset.GetExternalVariables())
		{
			// Public only: a modular rig may configure or bind no other.
			if (Variable.GetProperty() == nullptr || !Variable.IsPublic())
			{
				continue;
			}
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("name"), Variable.GetName().ToString());
			Object->SetStringField(TEXT("type"), Variable.GetExtendedCPPType().ToString());
			Object->SetStringField(TEXT("default"), DefaultValueText(Variable));
			Object->SetBoolField(TEXT("readOnly"), Variable.IsReadOnly() || Variable.GetProperty()->HasAnyPropertyFlags(CPF_BlueprintReadOnly));
			Object->SetStringField(TEXT("category"), Variable.GetProperty()->GetMetaData(TEXT("Category")));
			Object->SetStringField(TEXT("description"), Variable.GetProperty()->GetMetaData(TEXT("ToolTip")));
			Variables.Add(MakeShared<FJsonValueObject>(Object));
		}
		Interface->SetArrayField(TEXT("variables"), Variables);

		// The calls GeneratePythonCommands writes for a module in a modular rig, except that later lines use the name the
		// controller returns: a name already taken comes back with a suffix.
		TStringBuilder<4096> Python;
		Python << TEXT("modular_rig_controller = asset.get_modular_rig_controller()\n");
		Python << FString::Printf(TEXT("module_name = modular_rig_controller.add_module_from_asset_reference(%s,unreal.ControlRigAssetReferenceLibrary.get_strong_reference_from_asset(unreal.load_object(None, %s)), %s)\n"),
			*RigVMPythonUtils::StringToPythonString(InModuleName),
			*RigVMPythonUtils::StringToPythonString(Asset.GetPathName()),
			*RigVMPythonUtils::StringToPythonString(TEXT("None")));
		if (Hierarchy && !Hierarchy->GetConnectorElements().IsEmpty())
		{
			Python << TEXT("# Connect: replace TARGETS with a list of unreal.RigElementKey and uncomment. Keep the default arguments, which check the targets.\n");
			for (const FRigConnectorElement* Connector : Hierarchy->GetConnectorElements())
			{
				Python << FString::Printf(TEXT("# modular_rig_controller.connect_connector_to_elements(%s, TARGETS)\n"), *ConnectorKeyPython(Connector->GetFName()));
			}
		}
		if (!Variables.IsEmpty())
		{
			Python << TEXT("# Configure: modular_rig_controller.set_config_value_in_module(module_name, VARIABLE, VALUE), VALUE a string spelled like that variable's \"default\".\n");
		}
		Interface->SetStringField(TEXT("python"), Python.ToString());
		return JsonObjectToString(Interface);
	}
}

const FName FControlRigModuleKnowledgeProvider::Alias(TEXT("controlrig.modules"));

FControlRigModuleKnowledgeProvider::FControlRigModuleKnowledgeProvider()
{
	// Loaded on demand rather than looked up, so the subscription cannot be skipped by construction order.
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetAddedHandle = AssetRegistry.OnAssetAdded().AddRaw(this, &FControlRigModuleKnowledgeProvider::OnAssetChanged);
	AssetUpdatedHandle = AssetRegistry.OnAssetUpdated().AddRaw(this, &FControlRigModuleKnowledgeProvider::OnAssetChanged);
	AssetRemovedHandle = AssetRegistry.OnAssetRemoved().AddRaw(this, &FControlRigModuleKnowledgeProvider::OnAssetChanged);
	AssetRenamedHandle = AssetRegistry.OnAssetRenamed().AddRaw(this, &FControlRigModuleKnowledgeProvider::OnAssetRenamed);
	// The guide and the default-root tag read the setting.
	SettingChangedHandle = UControlRigSettings::Get()->OnSettingChanged().AddRaw(this, &FControlRigModuleKnowledgeProvider::OnSettingChanged);
}

FControlRigModuleKnowledgeProvider::~FControlRigModuleKnowledgeProvider()
{
	// Null once the asset registry module has unloaded, which also dropped the subscriptions.
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnAssetAdded().Remove(AssetAddedHandle);
		AssetRegistry->OnAssetUpdated().Remove(AssetUpdatedHandle);
		AssetRegistry->OnAssetRemoved().Remove(AssetRemovedHandle);
		AssetRegistry->OnAssetRenamed().Remove(AssetRenamedHandle);
	}
	if (UObjectInitialized())
	{
		UControlRigSettings::Get()->OnSettingChanged().Remove(SettingChangedHandle);
	}
}

FString FControlRigModuleKnowledgeProvider::GetDescription() const
{
	return TEXT(
		"The rig modules a modular rig can be built from, one entry per module asset: what it accepts, what it builds and"
		" what can be configured. Read the entry \"guide\" first: how to create the rig, which module it already holds, and"
		" how to connect and check the result. Modules a variant tag marks invalid (\"Outdated\") are left out, as the"
		" editor's module browser hides them. Search by name, category, keywords or description; a hit's id is the module's asset path."
		" Fetch one entry for its full body: \"connectors\" (name, primary or secondary, optional, array, and the rules for"
		" what they may connect to), \"promises\" (the elements the module will create, which other modules' connectors can"
		" target; \"guaranteed\" is false for one built only under some settings, a label is not necessarily the element's name, and \"promisesUnknown\" is set when the module was never"
		" analyzed), \"variables\" (its public variables with type and default value), and \"python\": the lines that add the"
		" module to a modular rig and connect and configure it, to fill in and run once `asset` holds the rig's editor asset."
		" Connector keys are prefixed with the module's name in the rig (\"Arm L/Hand Bone\"). For whole modular rigs as"
		" examples, read controlrig.rigs.python."
		" Every module is tagged \"rig-type:rig-module\", plus each segment of its category and each keyword, in lower case;"
		" the module new modular rigs start with is also tagged \"default-root-module\".");
}

void FControlRigModuleKnowledgeProvider::Build(TArray<FKnowledgeBaseEntry>& OutEntries)
{
	using namespace UE::ControlRigKnowledgeBase::Assets;
	using namespace UE::ControlRigKnowledgeBase::ModulePrivate;

	bBuiltOffGameThread = !IsInGameThread();
	const FSoftObjectPath DefaultRootModule = UControlRigSettings::Get()->DefaultRootModule;
	OutEntries.Add(MakeGuideEntry(DefaultRootModule));

	for (const FAssetData& Asset : GetControlRigAssets())
	{
		const TOptional<EControlRigType> RigType = ReadControlRigType(Asset);
		if (!RigType.IsSet() || RigType.GetValue() != EControlRigType::RigModule)
		{
			continue;
		}

		FKnowledgeBaseEntry& Entry = OutEntries.AddDefaulted_GetRef();
		Entry.Id = Asset.GetSoftObjectPath().ToString();
		Entry.Source = Entry.Id;
		Entry.Tags.Add(FString(TEXT("rig-type:")) + RigTypeName(EControlRigType::RigModule));

		const FString Name = Asset.AssetName.ToString();
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("assetPath"), Entry.Id);
		Body->SetStringField(TEXT("name"), Name);

		// The setting may name the asset or its generated class, so compare packages.
		if (DefaultRootModule.GetLongPackageFName() == Asset.PackageName)
		{
			Entry.Tags.Add(TEXT("default-root-module"));
			Body->SetStringField(TEXT("addedToNewModularRigs"), FString::Printf(
				TEXT("Every new modular rig already holds this module, named \"%s\"; connect it rather than adding another."), DefaultRootModuleName));
		}

		FRigModuleSettings Settings;
		if (ReadRigModuleSettings(Asset, Settings))
		{
			AddLowerCaseTags(Settings.Category, TEXT("|/"), Entry.Tags);
			AddLowerCaseTags(Settings.Keywords, TEXT(",;"), Entry.Tags);
			Body->SetStringField(TEXT("defaultModuleName"), Settings.Identifier.Name);
			Body->SetStringField(TEXT("category"), Settings.Category);
			Body->SetStringField(TEXT("keywords"), Settings.Keywords);
			Body->SetStringField(TEXT("description"), Settings.Description);
		}

		Entry.Summary = Settings.Description.IsEmpty()
			? FString::Printf(TEXT("%s: a rig module."), *Name)
			: FString::Printf(TEXT("%s: %s"), *Name, *Settings.Description);
		Entry.Body = JsonObjectToString(Body);
	}
}

bool FControlRigModuleKnowledgeProvider::LazyEnrichEntry(const FString& InEntryId, FKnowledgeBaseEntry& InOutEntry)
{
	using namespace UE::ControlRigKnowledgeBase::Assets;
	using namespace UE::ControlRigKnowledgeBase::ModulePrivate;

	if (InEntryId.Equals(GuideEntryId, ESearchCase::CaseSensitive))
	{
		return false;
	}

	TSharedPtr<FJsonObject> Body;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InOutEntry.Body), Body) || !Body.IsValid())
	{
		return false;
	}

	FString ModuleName;
	if (!Body->TryGetStringField(TEXT("defaultModuleName"), ModuleName) || ModuleName.IsEmpty())
	{
		Body->TryGetStringField(TEXT("name"), ModuleName);
	}

	FString Unavailable;
	const auto Derive = [&InEntryId, &ModuleName, &Unavailable](bool& bOutStore) -> TOptional<FString>
	{
		return DeriveInterface(InEntryId, ModuleName, Unavailable, bOutStore);
	};
	// The key does not cover the promise setting; with promises off the interface says so, which is never stored.
	bool bUnusedStore = false;
	const TOptional<FString> Interface = UE::ControlRig::Promises::ArePromisesEnabled()
		? UE::KnowledgeBase::GetOrDeriveAssetText(FSoftObjectPath(InEntryId), InterfaceCacheBucket, InterfaceCacheVersion, Derive)
		: Derive(bUnusedStore);

	TSharedPtr<FJsonObject> InterfaceObject;
	if (Interface.IsSet() && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Interface.GetValue()), InterfaceObject) && InterfaceObject.IsValid())
	{
		// The key type is FString or a shared string depending on the build's JSON configuration.
		for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Field : InterfaceObject->Values)
		{
			Body->SetField(*Field.Key, Field.Value);
		}
	}
	else
	{
		Body->SetStringField(TEXT("interfaceUnavailable"), Unavailable);
	}

	InOutEntry.Body = JsonObjectToString(Body.ToSharedRef());
	return true;
}

void FControlRigModuleKnowledgeProvider::OnAssetChanged(const FAssetData& InAssetData)
{
	// Any Control Rig, not only a module: one saved as another rig type must leave the list. The list reads only
	// registry tags, so rebuilding it is cheap.
	if (UE::ControlRigKnowledgeBase::Assets::ReadControlRigType(InAssetData).IsSet())
	{
		FKnowledgeBaseRegistry::Get().Invalidate(Alias);
	}
}

void FControlRigModuleKnowledgeProvider::OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath)
{
	OnAssetChanged(InAssetData);
}

void FControlRigModuleKnowledgeProvider::OnSettingChanged(UObject* InSettings, FPropertyChangedEvent& InEvent)
{
	if (InEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UControlRigSettings, DefaultRootModule))
	{
		FKnowledgeBaseRegistry::Get().Invalidate(Alias);
	}
}
