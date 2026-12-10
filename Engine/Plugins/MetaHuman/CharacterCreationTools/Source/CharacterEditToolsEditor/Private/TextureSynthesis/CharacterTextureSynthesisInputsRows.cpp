// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesis/CharacterTextureSynthesisInputsRows.h"

#include "CharacterEditToolsLog.h"
#include "ContextObjectStore.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "InteractiveToolManager.h"
#include "MaterialEdit/Customization/CharacterMaterialEditLeafStructRows.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisInputs.h"
#include "TextureSynthesisModel.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditLeafStructRegistry.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSynthesisMappings.h"
#include "Tools/TextureSynthesis/CharacterEditTextureSynthesisTool.h"
#include "TextureSynthesisSession.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CharacterTextureSynthesisInputsRows"

namespace UE::CharacterTextureSynthesisInputsRows::Private
{
	/** Whether the panel's config holds the texture synthesis mapping and an appearance reads its inputs from InPath. */
	bool IsMappedInputs(const UCharacterMaterialEditConfig* InConfig, FName InPath)
	{
		if (!IsValid(InConfig))
		{
			return false;
		}

		for (const UCharacterMaterialEditMapping* Mapping : InConfig->Mappings)
		{
			const UCharacterMaterialEditTextureSynthesisMappings* SynthesisMappings = Cast<UCharacterMaterialEditTextureSynthesisMappings>(Mapping);
			if (SynthesisMappings && SynthesisMappings->GetMappedProperties().Contains(InPath))
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * The texture synthesis tools of the panel's character. The panel edits a property set of an interactive tool, whose tool
	 * manager's context store holds the host's tool registry, as for every CCT interactive tool.
	 */
	TArray<TWeakObjectPtr<UCharacterEditTextureSynthesisTool>> FindTextureSynthesisTools(const TSharedRef<IPropertyHandle>& InHandle)
	{
		TArray<TWeakObjectPtr<UCharacterEditTextureSynthesisTool>> Tools;
		TArray<UObject*> OuterObjects;
		InHandle->GetOuterObjects(OuterObjects);
		for (const UObject* Outer : OuterObjects)
		{
			const UInteractiveToolManager* ToolManager = Outer ? Outer->GetTypedOuter<UInteractiveToolManager>() : nullptr;
			const UContextObjectStore* ContextStore = ToolManager ? ToolManager->GetContextObjectStore() : nullptr;
			const UCharacterEditToolRegistry* Registry = ContextStore ? ContextStore->FindContext<UCharacterEditToolRegistry>() : nullptr;
			if (!Registry)
			{
				continue;
			}

			Registry->ForEachTool([&Tools](TNotNull<UCharacterEditToolBase*> InTool)
			{
				if (UCharacterEditTextureSynthesisTool* Tool = Cast<UCharacterEditTextureSynthesisTool>(InTool))
				{
					Tools.AddUnique(Tool);
				}
			});
		}
		return Tools;
	}

	/** Says why the model's rows wait (loading, failed, unavailable); shown only while the model is not ready. */
	void AddStatusRow(const FCharacterTextureSynthesisInputsRowArgs& InArgs)
	{
		const FText Label = LOCTEXT("TextureSynthesis", "Texture Synthesis");
		const TSharedRef<FCharacterTextureSynthesisInputsContext> Context = InArgs.Context;
		InArgs.AddRow(Label)
			.Visibility(TAttribute<EVisibility>::CreateLambda([Context]()
			{
				return Context->IsShown() && !Context->GetReadySession() ? EVisibility::Visible : EVisibility::Collapsed;
			}))
			.OverrideResetToDefault(FResetToDefaultOverride::Hide())
			.NameContent()
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FAppStyle::Get().GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			]
			.ValueContent()
			.MinDesiredWidth(125.0f)
			.MaxDesiredWidth(300.0f)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.AutoWrapText(true)
				.Text_Lambda([Context]()
				{
					return Context->GetStatusText();
				})
			];
	}

	/**
	 * Replaces a mapped inputs property of InStruct with the status row and the rows of its builder (or its property
	 * rows). Unmapped ones keep the ordinary row, so Show Unmapped retains its warning and row.
	 */
	bool AddInputsRows(const UScriptStruct* InStruct, const FCharacterMaterialEditLeafStructRowArgs& InArgs)
	{
		const FStructProperty* InputsProperty = CastField<FStructProperty>(InArgs.Handle->GetProperty());
		if (!InputsProperty || InputsProperty->Struct != InStruct || !IsMappedInputs(InArgs.Details.GetConfig(), InArgs.Path))
		{
			return false;
		}

		TArray<TWeakObjectPtr<UCharacterEditTextureSynthesisTool>> Tools = FindTextureSynthesisTools(InArgs.Handle);
		UE_CLOGF(Tools.IsEmpty(), LogCharacterEditTools, Verbose, "Texture synthesis inputs '%ls': no texture synthesis tool in the panel's tool registry; the rows stay hidden",
			*InArgs.Path.ToString());

		const FCharacterTextureSynthesisInputsRowArgs Args
		{
			InArgs.ChildBuilder,
			InArgs.ParentGroup,
			InArgs.Handle,
			MakeShared<FCharacterTextureSynthesisInputsContext>(MoveTemp(Tools), InArgs.Path),
			InArgs.MakePropertyReset,
		};
		AddStatusRow(Args);
		if (const FCharacterTextureSynthesisInputsRowBuilder* Builder = FCharacterTextureSynthesisInputsRowRegistry::Get().FindBuilder(InStruct))
		{
			(*Builder)(Args);
		}
		else
		{
			FCharacterTextureSynthesisInputsRowRegistry::AddDefaultRows(Args);
		}
		return true;
	}
}

FCharacterTextureSynthesisInputsContext::FCharacterTextureSynthesisInputsContext(TArray<TWeakObjectPtr<UCharacterEditTextureSynthesisTool>> InTools, FName InPropertyPath)
	: Tools(MoveTemp(InTools))
	, PropertyPath(InPropertyPath)
{
}

UCharacterEditTextureSynthesisTool* FCharacterTextureSynthesisInputsContext::FindTool() const
{
	for (const TWeakObjectPtr<UCharacterEditTextureSynthesisTool>& WeakTool : Tools)
	{
		UCharacterEditTextureSynthesisTool* Tool = WeakTool.Get();
		if (IsValid(Tool) && Tool->IsActive() && Tool->GetInputsProperty() == PropertyPath)
		{
			return Tool;
		}
	}
	return nullptr;
}

bool FCharacterTextureSynthesisInputsContext::IsShown() const
{
	return FindTool() != nullptr;
}

TSharedPtr<UE::TextureSynthesis::FTextureSynthesisSession> FCharacterTextureSynthesisInputsContext::GetReadySession() const
{
	const UCharacterEditTextureSynthesisTool* Tool = FindTool();
	return Tool && Tool->IsModelReady() ? Tool->GetSession() : nullptr;
}

TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> FCharacterTextureSynthesisInputsContext::GetReadyModel() const
{
	const TSharedPtr<UE::TextureSynthesis::FTextureSynthesisSession> Session = GetReadySession();
	TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> Model = Session ? Session->GetModel() : nullptr;
	return Model && Model->IsValid() ? Model : nullptr;
}

FText FCharacterTextureSynthesisInputsContext::GetStatusText() const
{
	const UCharacterEditTextureSynthesisTool* Tool = FindTool();
	if (!Tool || !Tool->GetSession())
	{
		return LOCTEXT("Unavailable", "Texture synthesis is not available for this character.");
	}
	if (!Tool->GetModelError().IsEmpty())
	{
		return FText::Format(LOCTEXT("Failed", "Texture synthesis failed to load: {0}"), Tool->GetModelError());
	}
	if (!Tool->IsModelReady())
	{
		return LOCTEXT("Loading", "Loading texture synthesis...");
	}
	return FText::GetEmpty();
}

FDetailWidgetRow& FCharacterTextureSynthesisInputsRowArgs::AddRow(const FText& InFilterString) const
{
	// Custom rows: the struct is one material edit value. Each row names the inputs property, so copy and paste carry
	// the whole value.
	FDetailWidgetRow& Row = ParentGroup ? ParentGroup->AddWidgetRow() : ChildBuilder.AddCustomRow(InFilterString);
	Row.PropertyHandleList({ InputsHandle });
	Row.FilterString(InFilterString);
	const TSharedRef<FCharacterTextureSynthesisInputsContext> RowContext = Context;
	Row.Visibility(TAttribute<EVisibility>::CreateLambda([RowContext]()
	{
		return RowContext->IsShown() ? EVisibility::Visible : EVisibility::Collapsed;
	}));
	return Row;
}

FCharacterTextureSynthesisInputsRowRegistry& FCharacterTextureSynthesisInputsRowRegistry::Get()
{
	static FCharacterTextureSynthesisInputsRowRegistry Registry;
	return Registry;
}

bool FCharacterTextureSynthesisInputsRowRegistry::Register(TNotNull<const UScriptStruct*> InStruct, FCharacterTextureSynthesisInputsRowBuilder InBuilder)
{
	if (!InStruct->IsChildOf(FTextureSynthesisInputsBase::StaticStruct()))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Texture synthesis inputs '%ls' not registered: the struct does not derive from FTextureSynthesisInputsBase",
			*InStruct->GetName());
		return false;
	}

	Builders.Add(InStruct, MoveTemp(InBuilder));

	// The rows edit the struct as one value, read by the texture synthesis mapping only: a direct mapping cannot make
	// anything of it.
	FCharacterMaterialEditLeafStruct LeafStruct;
	LeafStruct.bDirectSource = false;
	LeafStruct.MappingKind = UCharacterMaterialEditTextureSynthesisMappings::LeafMappingKind;
	FCharacterMaterialEditLeafStructRegistry::Get().Register(InStruct, MoveTemp(LeafStruct));

	// The leaf row builder looks the struct's builder up when it runs, so re-registering the struct replaces it.
	FCharacterMaterialEditLeafStructRowRegistry::Get().Register(InStruct, [Struct = static_cast<const UScriptStruct*>(InStruct)](const FCharacterMaterialEditLeafStructRowArgs& InArgs)
	{
		return UE::CharacterTextureSynthesisInputsRows::Private::AddInputsRows(Struct, InArgs);
	});
	return true;
}

void FCharacterTextureSynthesisInputsRowRegistry::Unregister(TNotNull<const UScriptStruct*> InStruct)
{
	if (Builders.Remove(InStruct) > 0)
	{
		FCharacterMaterialEditLeafStructRowRegistry::Get().Unregister(InStruct);
		FCharacterMaterialEditLeafStructRegistry::Get().Unregister(InStruct);
	}
}

TArray<const UScriptStruct*> FCharacterTextureSynthesisInputsRowRegistry::RegisterDefaultRows(TConstArrayView<const UClass*> InConfigClasses)
{
	TArray<const UScriptStruct*> Registered;
	for (const UClass* ConfigClass : InConfigClasses)
	{
		if (!ConfigClass || !ConfigClass->IsChildOf(UTextureSynthesisConfig::StaticClass()) || ConfigClass->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}
		const UScriptStruct* InputsStruct = ConfigClass->GetDefaultObject<UTextureSynthesisConfig>()->GetInputsStruct();
		if (InputsStruct && !IsRegistered(InputsStruct) && Register(InputsStruct))
		{
			UE_LOGF(LogCharacterEditTools, Log, "Texture synthesis inputs '%ls' of the model kind %ls: drawn by their property rows", *InputsStruct->GetName(), *ConfigClass->GetName());
			Registered.Add(InputsStruct);
		}
	}
	return Registered;
}

bool FCharacterTextureSynthesisInputsRowRegistry::IsRegistered(const UScriptStruct* InStruct) const
{
	return InStruct && Builders.Contains(InStruct);
}

const FCharacterTextureSynthesisInputsRowBuilder* FCharacterTextureSynthesisInputsRowRegistry::FindBuilder(const UScriptStruct* InStruct) const
{
	const FCharacterTextureSynthesisInputsRowBuilder* Builder = InStruct ? Builders.Find(InStruct) : nullptr;
	return Builder && *Builder ? Builder : nullptr;
}

void FCharacterTextureSynthesisInputsRowRegistry::AddDefaultRows(const FCharacterTextureSynthesisInputsRowArgs& InArgs)
{
	const TSharedRef<FCharacterTextureSynthesisInputsContext> Context = InArgs.Context;
	const TAttribute<EVisibility> ShownVisibility = TAttribute<EVisibility>::CreateLambda([Context]()
	{
		return Context->IsShown() ? EVisibility::Visible : EVisibility::Collapsed;
	});

	uint32 NumChildren = 0;
	InArgs.InputsHandle->GetNumChildren(NumChildren);
	for (uint32 Index = 0; Index < NumChildren; ++Index)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = InArgs.InputsHandle->GetChildHandle(Index);
		if (!ChildHandle.IsValid() || !ChildHandle->IsValidHandle())
		{
			continue;
		}

		IDetailPropertyRow& Row = InArgs.ParentGroup ? InArgs.ParentGroup->AddPropertyRow(ChildHandle.ToSharedRef()) : InArgs.ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
		Row.Visibility(ShownVisibility);
		if (InArgs.MakePropertyReset)
		{
			Row.OverrideResetToDefault(InArgs.MakePropertyReset(ChildHandle.ToSharedRef()));
		}
	}
}

#undef LOCTEXT_NAMESPACE
