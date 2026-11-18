// Copyright Epic Games, Inc. All Rights Reserved.

#include "Customizations/NiagaraRendererMaterialParametersCustomization.h"

#include "NiagaraDataInterface.h"
#include "NiagaraRendererProperties.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/Texture.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraRendererMaterialParametersCustomization"

namespace NiagaraRendererMaterialParametersCustomizationPrivate
{
	struct FRendererMaterialParameter
	{
		FName Name;
		EMaterialParameterType Type = EMaterialParameterType::None;
		FString Description;

		bool operator==(const FRendererMaterialParameter& Other) const { return Name == Other.Name && Type == Other.Type; }
	};

	TArray<FRendererMaterialParameter> GatherMaterialParameters(const UNiagaraRendererProperties* Renderer)
	{
		TArray<FRendererMaterialParameter> MaterialParameters;
		if (Renderer == nullptr)
		{
			return MaterialParameters;
		}

		TArray<UMaterialInterface*> Materials;
		Renderer->GetUsedMaterials(nullptr, Materials);

		TArray<FMaterialParameterInfo> ParameterInfos;
		TArray<FGuid> ParameterIds;
		for (const UMaterialInterface* Material : Materials)
		{
			if (Material == nullptr)
			{
				continue;
			}

			for (EMaterialParameterType ParameterType : UE::Niagara::MaterialParameters::GetSupportedParameterTypes())
			{
				Material->GetAllParameterInfoOfType(ParameterType, ParameterInfos, ParameterIds);
				for (const FMaterialParameterInfo& ParameterInfo : ParameterInfos)
				{
					// MIDs set parameters by name which only reaches global parameters, static switches are baked into the MIC so any association works
					if (ParameterType != EMaterialParameterType::StaticSwitch && ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
					{
						continue;
					}

					FRendererMaterialParameter MaterialParameter{ ParameterInfo.Name, ParameterType };
					if (!MaterialParameters.Contains(MaterialParameter))
					{
						Material->GetParameterDesc(ParameterInfo, MaterialParameter.Description);
						MaterialParameters.Add(MoveTemp(MaterialParameter));
					}
				}
			}
		}

		MaterialParameters.StableSort([](const FRendererMaterialParameter& Lhs, const FRendererMaterialParameter& Rhs) { return Lhs.Name.LexicalLess(Rhs.Name); });
		return MaterialParameters;
	}

	uint32 HashMaterialParameters(const UNiagaraRendererProperties* Renderer)
	{
		uint32 Hash = 0;
		for (const FRendererMaterialParameter& MaterialParameter : GatherMaterialParameters(Renderer))
		{
			Hash = HashCombineFast(Hash, HashCombineFast(GetTypeHash(MaterialParameter.Name), GetTypeHash(MaterialParameter.Type)));
		}
		return Hash;
	}

	/** Lists the renderer material parameters grouped by type, parameters already used by another entry are disabled. */
	void BuildMaterialParameterMenu(FMenuBuilder& MenuBuilder, const UNiagaraRendererProperties* Renderer, const TArray<FNiagaraRendererMaterialParameter>* ExistingParameters, const FNiagaraRendererMaterialParameter* CurrentParameter, TFunctionRef<FExecuteAction(FName, EMaterialParameterType)> MakeSelectAction)
	{
		const TArray<FRendererMaterialParameter> MaterialParameters = GatherMaterialParameters(Renderer);
		if (MaterialParameters.IsEmpty())
		{
			MenuBuilder.AddWidget(SNew(STextBlock).Text(LOCTEXT("NoMaterialParameters", "No parameters found on the renderer materials.")), FText::GetEmpty());
			return;
		}

		for (EMaterialParameterType ParameterType : UE::Niagara::MaterialParameters::GetSupportedParameterTypes())
		{
			if (!MaterialParameters.ContainsByPredicate([ParameterType](const FRendererMaterialParameter& MaterialParameter) { return MaterialParameter.Type == ParameterType; }))
			{
				continue;
			}

			const FText TypeText = StaticEnum<EMaterialParameterType>()->GetDisplayNameTextByValue(int64(ParameterType));
			MenuBuilder.BeginSection(NAME_None, TypeText);
			for (const FRendererMaterialParameter& MaterialParameter : MaterialParameters)
			{
				if (MaterialParameter.Type != ParameterType)
				{
					continue;
				}

				const FName ParameterName = MaterialParameter.Name;
				const bool bInUse = ExistingParameters && ExistingParameters->ContainsByPredicate(
					[ParameterName, CurrentParameter](const FNiagaraRendererMaterialParameter& Existing)
					{
						return &Existing != CurrentParameter && Existing.MaterialParameterName == ParameterName;
					}
				);

				FText TooltipText = FText::Format(LOCTEXT("SelectMaterialParameter", "Set the {0} parameter '{1}'."), TypeText, FText::FromName(ParameterName));
				if (bInUse)
				{
					TooltipText = LOCTEXT("MaterialParameterInUse", "This material parameter is already set.");
				}
				else if (!MaterialParameter.Description.IsEmpty())
				{
					TooltipText = FText::Format(LOCTEXT("SelectMaterialParameterWithDescription", "{0}\nDescription: {1}"), TooltipText, FText::FromString(MaterialParameter.Description));
				}

				MenuBuilder.AddMenuEntry(
					FText::FromName(ParameterName),
					TooltipText,
					FSlateIcon(),
					FUIAction(MakeSelectAction(ParameterName, ParameterType), FCanExecuteAction::CreateLambda([bInUse]() { return !bInUse; }))
				);
			}
			MenuBuilder.EndSection();
		}
	}

}

//////////////////////////////////////////////////////////////////////////

TSharedRef<IPropertyTypeCustomization> FNiagaraRendererMaterialParametersCustomization::MakeInstance()
{
	return MakeShared<FNiagaraRendererMaterialParametersCustomization>();
}

FNiagaraRendererMaterialParametersCustomization::~FNiagaraRendererMaterialParametersCustomization()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
	if (ParametersArrayHandle.IsValid())
	{
		ParametersArrayHandle->UnregisterOnNumElementsChanged(NumParametersChangedHandle);
	}
}

void FNiagaraRendererMaterialParametersCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	StructPropertyHandle = InStructPropertyHandle;
	ParametersPropertyHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FNiagaraRendererMaterialParameters, Parameters));
	PropertyUtilities = StructCustomizationUtils.GetPropertyUtilities();

	TArray<UObject*> OuterObjects;
	InStructPropertyHandle->GetOuterObjects(OuterObjects);
	RendererWeakPtr = OuterObjects.Num() == 1 ? Cast<UNiagaraRendererProperties>(OuterObjects[0]) : nullptr;

	if (RendererWeakPtr.IsValid() && !ObjectPropertyChangedHandle.IsValid())
	{
		MaterialParametersHash = HashMaterialParameters(RendererWeakPtr.Get());
		ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FNiagaraRendererMaterialParametersCustomization::OnObjectPropertyChanged);
	}

	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SComboButton)
			.IsEnabled(RendererWeakPtr.IsValid())
			.ContentPadding(2)
			.ToolTipText(LOCTEXT("AddMaterialParameterTooltip", "Add a parameter found on the renderer materials."))
			.OnGetMenuContent(this, &FNiagaraRendererMaterialParametersCustomization::OnGetAddMenuContent)
			.ButtonContent()
			[
				SNew(STextBlock).Font(IDetailLayoutBuilder::GetDetailFont()).Text(LOCTEXT("AddMaterialParameter", "Add Parameter"))
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.0f, 0.0f)
		[
			PropertyCustomizationHelpers::MakeAddButton(FSimpleDelegate::CreateSP(this, &FNiagaraRendererMaterialParametersCustomization::AddEmptyParameter), LOCTEXT("AddEmptyMaterialParameterTooltip", "Add an empty parameter, the name can be typed for materials assigned at runtime."))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			PropertyCustomizationHelpers::MakeEmptyButton(FSimpleDelegate::CreateSP(this, &FNiagaraRendererMaterialParametersCustomization::EmptyParameters), LOCTEXT("EmptyMaterialParametersTooltip", "Remove all parameters."))
		]
	];
}

void FNiagaraRendererMaterialParametersCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	if (ParametersArrayHandle.IsValid())
	{
		ParametersArrayHandle->UnregisterOnNumElementsChanged(NumParametersChangedHandle);
	}

	ParametersArrayHandle = ParametersPropertyHandle.IsValid() ? ParametersPropertyHandle->AsArray() : nullptr;
	if (!ParametersArrayHandle.IsValid())
	{
		return;
	}

	// Elements are added directly so the parameters are one expansion away rather than two
	NumParametersChangedHandle = ParametersArrayHandle->SetOnNumElementsChanged(FSimpleDelegate::CreateSP(this, &FNiagaraRendererMaterialParametersCustomization::RequestRefresh));

	uint32 NumParameters = 0;
	ParametersArrayHandle->GetNumElements(NumParameters);
	for (uint32 ParameterIndex = 0; ParameterIndex < NumParameters; ++ParameterIndex)
	{
		ChildBuilder.AddProperty(ParametersArrayHandle->GetElement(ParameterIndex));
	}
}

void FNiagaraRendererMaterialParametersCustomization::AddEmptyParameter() const
{
	if (ParametersArrayHandle.IsValid())
	{
		ParametersArrayHandle->AddItem();
		RequestRefresh();
	}
}

void FNiagaraRendererMaterialParametersCustomization::EmptyParameters() const
{
	if (ParametersArrayHandle.IsValid())
	{
		ParametersArrayHandle->EmptyArray();
		RequestRefresh();
	}
}

void FNiagaraRendererMaterialParametersCustomization::RequestRefresh() const
{
	if (PropertyUtilities.IsValid())
	{
		PropertyUtilities->RequestForceRefresh();
	}
}

FNiagaraRendererMaterialParameters* FNiagaraRendererMaterialParametersCustomization::GetMaterialParameters() const
{
	UNiagaraRendererProperties* Renderer = RendererWeakPtr.Get();
	if (Renderer == nullptr || !StructPropertyHandle.IsValid() || !StructPropertyHandle->IsValidHandle())
	{
		return nullptr;
	}
	return reinterpret_cast<FNiagaraRendererMaterialParameters*>(StructPropertyHandle->GetValueBaseAddress(reinterpret_cast<uint8*>(Renderer)));
}

TSharedRef<SWidget> FNiagaraRendererMaterialParametersCustomization::OnGetAddMenuContent() const
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	FMenuBuilder MenuBuilder(true, nullptr);
	const FNiagaraRendererMaterialParameters* MaterialParameters = GetMaterialParameters();
	BuildMaterialParameterMenu(
		MenuBuilder,
		RendererWeakPtr.Get(),
		MaterialParameters ? &MaterialParameters->Parameters : nullptr,
		nullptr,
		[this](FName ParameterName, EMaterialParameterType ParameterType)
		{
			return FExecuteAction::CreateSP(this, &FNiagaraRendererMaterialParametersCustomization::AddParameter, ParameterName, ParameterType);
		}
	);
	return MenuBuilder.MakeWidget();
}

void FNiagaraRendererMaterialParametersCustomization::AddParameter(FName MaterialParameterName, EMaterialParameterType MaterialParameterType) const
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	UNiagaraRendererProperties* Renderer = RendererWeakPtr.Get();
	FNiagaraRendererMaterialParameters* MaterialParameters = GetMaterialParameters();
	if (Renderer == nullptr || MaterialParameters == nullptr || !ParametersPropertyHandle.IsValid())
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("AddMaterialParameterTransaction", "Add Material Parameter"));
	Renderer->Modify();
	ParametersPropertyHandle->NotifyPreChange();

	FNiagaraRendererMaterialParameter& Parameter = MaterialParameters->FindOrAddParameter(MaterialParameterName, UE::Niagara::MaterialParameters::GetDefaultValueType(MaterialParameterType));
	Parameter.ResetToType(MaterialParameterType, Renderer);

	ParametersPropertyHandle->NotifyPostChange(EPropertyChangeType::ArrayAdd);
	ParametersPropertyHandle->NotifyFinishedChangingProperties();
	RequestRefresh();
}

void FNiagaraRendererMaterialParametersCustomization::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	UNiagaraRendererProperties* Renderer = RendererWeakPtr.Get();
	if (Renderer == nullptr || !PropertyUtilities.IsValid() || (Object != Renderer && !Object->IsA<UMaterialInterface>()))
	{
		return;
	}

	const uint32 NewMaterialParametersHash = HashMaterialParameters(Renderer);
	if (NewMaterialParametersHash != MaterialParametersHash)
	{
		MaterialParametersHash = NewMaterialParametersHash;
		PropertyUtilities->RequestForceRefresh();
	}
}

//////////////////////////////////////////////////////////////////////////

TSharedRef<IPropertyTypeCustomization> FNiagaraRendererMaterialParameterBindingCustomization::MakeInstance()
{
	return MakeShared<FNiagaraRendererMaterialParameterBindingCustomization>();
}

void FNiagaraRendererMaterialParameterBindingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	PropertyUtilities = StructCustomizationUtils.GetPropertyUtilities();

	TargetParameterType = EMaterialParameterType::None;
	bIsKnownMaterialParameter = false;
	BuiltConstantType = FNiagaraTypeDefinition();
	TArray<UObject*> OuterObjects;
	InPropertyHandle->GetOuterObjects(OuterObjects);
	if (OuterObjects.Num() == 1 && OuterObjects[0] != nullptr)
	{
		if (const FNiagaraRendererMaterialParameter* Parameter = reinterpret_cast<const FNiagaraRendererMaterialParameter*>(InPropertyHandle->GetValueBaseAddress(reinterpret_cast<uint8*>(OuterObjects[0]))))
		{
			TargetParameterType = UE::Niagara::MaterialParameters::FindMaterialParameterType(Cast<UNiagaraRendererProperties>(OuterObjects[0]), Parameter->MaterialParameterName);
			bIsKnownMaterialParameter = TargetParameterType != EMaterialParameterType::None;
			if (!bIsKnownMaterialParameter)
			{
				TargetParameterType = Parameter->GetMaterialParameterType();
			}
			BuiltConstantType = Parameter->AllowConstantValue() ? Parameter->GetConstantTypeDef() : FNiagaraTypeDefinition();
		}
	}

	FNiagaraParameterBindingInterfaceCustomization::CustomizeHeader(InPropertyHandle, HeaderRow, StructCustomizationUtils);
}

void FNiagaraRendererMaterialParameterBindingCustomization::OnBindingValueChanged()
{
	FNiagaraParameterBindingInterfaceCustomization::OnBindingValueChanged();

	// Binding a data interface or an undo can change the constant type, which needs a different value editor
	const FNiagaraRendererMaterialParameter* Parameter = GetMaterialParameter();
	const FNiagaraTypeDefinition ConstantType = Parameter != nullptr && Parameter->AllowConstantValue() ? Parameter->GetConstantTypeDef() : FNiagaraTypeDefinition();
	if (Parameter != nullptr && ConstantType != BuiltConstantType)
	{
		RequestRefresh();
	}
}

void FNiagaraRendererMaterialParameterBindingCustomization::RequestRefresh() const
{
	if (PropertyUtilities.IsValid())
	{
		PropertyUtilities->RequestForceRefresh();
	}
}

void FNiagaraRendererMaterialParameterBindingCustomization::BuildHeaderRow(FDetailWidgetRow& HeaderRow, const TSharedRef<SWidget>& ValueContent)
{
	HeaderRow
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.MinDesiredWidth(250.0f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
		[
			CreateNameLineContent()
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
		[
			ValueContent
		]
	];
}

TSharedRef<SWidget> FNiagaraRendererMaterialParameterBindingCustomization::CreateNameLineContent()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SEditableTextBox)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.HintText(LOCTEXT("MaterialParameterNameHint", "Parameter Name"))
			.ToolTipText(LOCTEXT("MaterialParameterNameTooltip", "Name of the material parameter to set, this does not need to exist on the renderer materials."))
			.Text(this, &FNiagaraRendererMaterialParameterBindingCustomization::GetMaterialParameterNameText)
			.OnVerifyTextChanged(this, &FNiagaraRendererMaterialParameterBindingCustomization::OnVerifyNameChanged)
			.OnTextCommitted(this, &FNiagaraRendererMaterialParameterBindingCustomization::OnNameCommitted)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SComboButton)
			.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
			.ContentPadding(1)
			.ToolTipText(LOCTEXT("SelectMaterialParameterTooltip", "Select a parameter from the renderer materials."))
			.OnGetMenuContent(this, &FNiagaraRendererMaterialParameterBindingCustomization::OnGetNameMenuContent)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SComboButton)
			.ContentPadding(1)
			.IsEnabled(!bIsKnownMaterialParameter)
			.ToolTipText(this, &FNiagaraRendererMaterialParameterBindingCustomization::GetParameterTypeTooltipText)
			.OnGetMenuContent(this, &FNiagaraRendererMaterialParameterBindingCustomization::OnGetParameterTypeMenuContent)
			.ButtonContent()
			[
				SNew(STextBlock).Font(IDetailLayoutBuilder::GetDetailFont()).Text(this, &FNiagaraRendererMaterialParameterBindingCustomization::GetParameterTypeText)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.0f, 0.0f, 0.0f, 0.0f)
		[
			PropertyCustomizationHelpers::MakeInsertDeleteDuplicateButton(
				FExecuteAction::CreateSP(this, &FNiagaraRendererMaterialParameterBindingCustomization::OnInsertParameter),
				FExecuteAction::CreateSP(this, &FNiagaraRendererMaterialParameterBindingCustomization::OnDeleteParameter),
				FExecuteAction::CreateSP(this, &FNiagaraRendererMaterialParameterBindingCustomization::OnDuplicateParameter)
			)
		];
}

void FNiagaraRendererMaterialParameterBindingCustomization::OnInsertParameter() const
{
	TSharedPtr<IPropertyHandle> ArrayPropertyHandle = PropertyHandle.IsValid() ? PropertyHandle->GetParentHandle() : nullptr;
	if (TSharedPtr<IPropertyHandleArray> ArrayHandle = ArrayPropertyHandle.IsValid() ? ArrayPropertyHandle->AsArray() : nullptr)
	{
		ArrayHandle->Insert(PropertyHandle->GetIndexInArray());
	}
}

void FNiagaraRendererMaterialParameterBindingCustomization::OnDeleteParameter() const
{
	TSharedPtr<IPropertyHandle> ArrayPropertyHandle = PropertyHandle.IsValid() ? PropertyHandle->GetParentHandle() : nullptr;
	if (TSharedPtr<IPropertyHandleArray> ArrayHandle = ArrayPropertyHandle.IsValid() ? ArrayPropertyHandle->AsArray() : nullptr)
	{
		ArrayHandle->DeleteItem(PropertyHandle->GetIndexInArray());
	}
}

void FNiagaraRendererMaterialParameterBindingCustomization::OnDuplicateParameter() const
{
	TSharedPtr<IPropertyHandle> ArrayPropertyHandle = PropertyHandle.IsValid() ? PropertyHandle->GetParentHandle() : nullptr;
	if (TSharedPtr<IPropertyHandleArray> ArrayHandle = ArrayPropertyHandle.IsValid() ? ArrayPropertyHandle->AsArray() : nullptr)
	{
		ArrayHandle->DuplicateItem(PropertyHandle->GetIndexInArray());
	}
}

FNiagaraRendererMaterialParameter* FNiagaraRendererMaterialParameterBindingCustomization::GetMaterialParameter() const
{
	return static_cast<FNiagaraRendererMaterialParameter*>(GetBinding());
}

UNiagaraRendererProperties* FNiagaraRendererMaterialParameterBindingCustomization::GetRenderer() const
{
	return Cast<UNiagaraRendererProperties>(WeakOwner.Get());
}

const TArray<FNiagaraRendererMaterialParameter>* FNiagaraRendererMaterialParameterBindingCustomization::GetExistingParameters() const
{
	UObject* OwnerObject = WeakOwner.Get();
	TSharedPtr<IPropertyHandle> ArrayPropertyHandle = PropertyHandle.IsValid() ? PropertyHandle->GetParentHandle() : nullptr;
	if (OwnerObject == nullptr || !ArrayPropertyHandle.IsValid() || !ArrayPropertyHandle->AsArray().IsValid())
	{
		return nullptr;
	}
	return reinterpret_cast<const TArray<FNiagaraRendererMaterialParameter>*>(ArrayPropertyHandle->GetValueBaseAddress(reinterpret_cast<uint8*>(OwnerObject)));
}

bool FNiagaraRendererMaterialParameterBindingCustomization::IsParameterNameInUse(FName MaterialParameterName) const
{
	const TArray<FNiagaraRendererMaterialParameter>* ExistingParameters = GetExistingParameters();
	const FNiagaraRendererMaterialParameter* CurrentParameter = GetMaterialParameter();
	return ExistingParameters && ExistingParameters->ContainsByPredicate(
		[MaterialParameterName, CurrentParameter](const FNiagaraRendererMaterialParameter& Existing)
		{
			return &Existing != CurrentParameter && Existing.MaterialParameterName == MaterialParameterName;
		}
	);
}

FText FNiagaraRendererMaterialParameterBindingCustomization::GetMaterialParameterNameText() const
{
	const FNiagaraRendererMaterialParameter* Parameter = GetMaterialParameter();
	return Parameter && !Parameter->MaterialParameterName.IsNone() ? FText::FromName(Parameter->MaterialParameterName) : FText::GetEmpty();
}

bool FNiagaraRendererMaterialParameterBindingCustomization::OnVerifyNameChanged(const FText& NewText, FText& OutErrorMessage) const
{
	if (NewText.ToString().Len() >= NAME_SIZE)
	{
		OutErrorMessage = LOCTEXT("MaterialParameterNameTooLong", "The material parameter name is too long.");
		return false;
	}
	if (IsParameterNameInUse(FName(NewText.ToString())))
	{
		OutErrorMessage = LOCTEXT("MaterialParameterNameInUse", "This material parameter is already set by another entry.");
		return false;
	}
	return true;
}

void FNiagaraRendererMaterialParameterBindingCustomization::OnNameCommitted(const FText& NewText, ETextCommit::Type CommitType) const
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	const FNiagaraRendererMaterialParameter* Parameter = GetMaterialParameter();
	if (Parameter == nullptr || NewText.ToString().Len() >= NAME_SIZE)
	{
		return;
	}
	const FName NewName(NewText.ToString());
	if (CommitType == ETextCommit::OnCleared || Parameter->MaterialParameterName == NewName || IsParameterNameInUse(NewName))
	{
		return;
	}

	// Names not found on the materials keep their current type as the material may be assigned at runtime
	const EMaterialParameterType KnownParameterType = UE::Niagara::MaterialParameters::FindMaterialParameterType(GetRenderer(), NewName);
	SetMaterialParameter(NewName, KnownParameterType != EMaterialParameterType::None ? KnownParameterType : TargetParameterType);
}

FText FNiagaraRendererMaterialParameterBindingCustomization::GetParameterTypeText() const
{
	return StaticEnum<EMaterialParameterType>()->GetDisplayNameTextByValue(int64(TargetParameterType));
}

FText FNiagaraRendererMaterialParameterBindingCustomization::GetParameterTypeTooltipText() const
{
	if (bIsKnownMaterialParameter)
	{
		return LOCTEXT("KnownParameterTypeTooltip", "The type of the material parameter, set by the renderer materials.");
	}
	return LOCTEXT("UnknownParameterTypeTooltip", "The parameter is not on the renderer materials, select the type of material parameter to set.");
}

TSharedRef<SWidget> FNiagaraRendererMaterialParameterBindingCustomization::OnGetParameterTypeMenuContent() const
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	FMenuBuilder MenuBuilder(true, nullptr);
	const FNiagaraRendererMaterialParameter* Parameter = GetMaterialParameter();
	const FName ParameterName = Parameter ? Parameter->MaterialParameterName : NAME_None;
	for (EMaterialParameterType ParameterType : UE::Niagara::MaterialParameters::GetSupportedParameterTypes())
	{
		MenuBuilder.AddMenuEntry(
			StaticEnum<EMaterialParameterType>()->GetDisplayNameTextByValue(int64(ParameterType)),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &FNiagaraRendererMaterialParameterBindingCustomization::SetMaterialParameter, ParameterName, ParameterType))
		);
	}
	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> FNiagaraRendererMaterialParameterBindingCustomization::OnGetNameMenuContent() const
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	FMenuBuilder MenuBuilder(true, nullptr);
	BuildMaterialParameterMenu(
		MenuBuilder,
		GetRenderer(),
		GetExistingParameters(),
		GetMaterialParameter(),
		[this](FName ParameterName, EMaterialParameterType ParameterType)
		{
			return FExecuteAction::CreateSP(this, &FNiagaraRendererMaterialParameterBindingCustomization::SetMaterialParameter, ParameterName, ParameterType);
		}
	);
	return MenuBuilder.MakeWidget();
}

void FNiagaraRendererMaterialParameterBindingCustomization::SetMaterialParameter(FName MaterialParameterName, EMaterialParameterType MaterialParameterType) const
{
	using namespace NiagaraRendererMaterialParametersCustomizationPrivate;

	FNiagaraRendererMaterialParameter* Parameter = GetMaterialParameter();
	if (Parameter == nullptr)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("SetMaterialParameterTransaction", "Set Material Parameter"));

	TArray<UObject*> Objects;
	PropertyHandle->GetOuterObjects(Objects);
	for (UObject* Object : Objects)
	{
		Object->Modify();
	}
	PropertyHandle->NotifyPreChange();

	const bool bNameChanged = MaterialParameterName != Parameter->MaterialParameterName;
	const bool bTypeChanged = MaterialParameterType != TargetParameterType;
	Parameter->MaterialParameterName = MaterialParameterName;
	if (bTypeChanged)
	{
		Parameter->ResetToType(MaterialParameterType, GetRenderer());
	}

	PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	PropertyHandle->NotifyFinishedChangingProperties();

	// The value widgets depend on the type and the type selector on the name, so the row needs rebuilding
	if (bNameChanged || bTypeChanged)
	{
		RequestRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
