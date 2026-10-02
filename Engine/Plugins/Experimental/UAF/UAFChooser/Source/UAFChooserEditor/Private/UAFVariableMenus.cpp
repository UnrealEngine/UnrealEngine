// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFVariableMenus.h"
#include "CoreMinimal.h"
#include "ChooserPlayerTraitData.h"
#include "DetailCategoryBuilder.h"
#include "IChooserParameterFloat.h"
#include "IChooserParameterGameplayTag.h"
#include "IChooserParameterProxyTable.h"
#include "IChooserParameterStruct.h"
#include "IObjectChooser.h"
#include "IPropertyAccessEditor.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Text/STextBlock.h"
#include "ObjectChooserWidgetFactories.h"

#include "ChooserParameters.h"
#include "UAFChooserOutputParameters.h"
#include "Features/IModularFeatures.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "UncookedOnlyUtils.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"
#include "Variables/UAFVariableScope.h"

#define LOCTEXT_NAMESPACE "UAFVariableMenus"

namespace UE::UAF::ChooserEditor
{

	void CollectSharedVariablesRecursive(TObjectPtr<const UUAFRigVMAsset> SharedVariables, TArray<TObjectPtr<const UUAFRigVMAsset>>& SharedVariablesList)
	{
		if (SharedVariables)
		{
			if (!SharedVariablesList.Contains(SharedVariables))
			{
				SharedVariablesList.Add(SharedVariables);

				for(auto& SharedVariablesRef : SharedVariables->GetReferencedVariableAssets())
				{
					CollectSharedVariablesRecursive(SharedVariablesRef, SharedVariablesList);
				}
			}
		}
	}

	// bRequireWritableScope filters out Input scope variables, for write only parameters.  UAF
	// can not write Input scope storage, so such a binding would never resolve at runtime.
	template <typename PropertyType>
	void CreateUAFVariableMenus(const FString& TypeFilter, UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged, bool bRequireWritableScope = false)
	{
		constexpr bool bOutput = requires(PropertyType P) { P.Output; };
		if (ContextClassOwner)
		{
			FString AlternateTypeFilter;
			if (TypeFilter.Len() > 0)
			{
				if (TypeFilter[TypeFilter.Len() - 1] == '*')
				{
					FString Trimmed = TypeFilter.TrimChar('*');
					AlternateTypeFilter = "TObjectPtr<" + Trimmed + ">";
				}
			}

			TConstArrayView<FInstancedStruct> ContextData;
			if (ContextClassOwner)
			{
				ContextData = ContextClassOwner->GetContextData();
			}


			TArray<TObjectPtr<const UUAFRigVMAsset>> SharedVariablesList;

			for(int ContextIndex = 0; ContextIndex < ContextData.Num(); ContextIndex++)
			{
				const FInstancedStruct &ContextEntry = ContextData[ContextIndex];
				if (const FUAFSharedVariablesContext* UAFSharedVariablesContext = ContextEntry.GetPtr<FUAFSharedVariablesContext>())
				{
					for (const TObjectPtr<UUAFSharedVariables>& SharedVariables : UAFSharedVariablesContext->SharedVariablesAssets)
					{
						CollectSharedVariablesRecursive(SharedVariables, SharedVariablesList);
					}
				}
			}


			for (const TObjectPtr<const UUAFRigVMAsset>& SharedVariables : SharedVariablesList)
			{
				if (SharedVariables)
				{
					// Internal/Local and Input variables compile into separate bags.
					const UStruct* InternalStructConst = SharedVariables->GetInternalVariableDefaults().GetPropertyBagStruct();
					const UStruct* InputStructConst = SharedVariables->GetInputVariableDefaults().GetPropertyBagStruct();
					UStruct* InternalStruct = const_cast<UStruct*>(InternalStructConst);
					UStruct* InputStruct = const_cast<UStruct*>(InputStructConst);
					UStruct* OutputStruct = const_cast<UStruct*>(static_cast<const UStruct*>(SharedVariables->GetOutputVariableDefaults().GetPropertyBagStruct()));

					// Show struct properties.
					MenuBuilder.AddSubMenu(
						SNew(STextBlock).Text(FText::FromName(SharedVariables->GetFName())),
						FNewMenuDelegate::CreateLambda([TypeFilter, AlternateTypeFilter, TransactionObject, InternalStruct, InputStruct, OutputStruct, Parameter, ContextClassOwner, SharedVariables, BindingChanged, bRequireWritableScope](FMenuBuilder& MenuBuilder)
							{
								// Make first chain element representing the index in the context array.
								TArray<TSharedPtr<FBindingChainElement>> BindingChain;
								BindingChain.Emplace(MakeShared<FBindingChainElement>(nullptr, 0));

								FPropertyBindingWidgetArgs Args;
								Args.bAllowPropertyBindings = true;


								Args.bAllowUObjectFunctions = !bOutput;
								Args.bAllowOnlyThreadSafeFunctions = true;

								auto CanBindProperty = [TypeFilter, AlternateTypeFilter, TransactionObject, SharedVariables, bRequireWritableScope](FProperty* Property, TConstArrayView<FBindingChainElement> InBindingChain)
									{
										if (!bOutput && InBindingChain.Num() > 2)
										{
											// for now, we only support binding directly to UAF variables (eg not members of structs)
											// so filter out anything with a deeper binding chain
											return false;
										}
										if constexpr (bOutput)
										{
											for (int32 Index = 1; Index < InBindingChain.Num(); ++Index)
											{
												const FBindingChainElement& Element = InBindingChain[Index];
												const FProperty* Field = Element.Field.IsUObject() ? nullptr : CastField<FProperty>(Element.Field.ToField());
												if (Element.ArrayIndex != INDEX_NONE || !Field || Field->ArrayDim != 1
													|| (Index + 1 < InBindingChain.Num() && !CastField<FStructProperty>(Field)))
												{
													return false;
												}
											}
										}

										// Chooser bindings read the variable from outside the owning asset, and Local-scope
										// variables are private to it. Offering one creates a binding that never resolves at runtime.
										if (Property != nullptr)
										{
											if (const UUAFRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData(SharedVariables.Get()))
											{
												const FName RootName = InBindingChain.Num() > 1 ? InBindingChain[1].Field.GetFName() : Property->GetFName();
												if (const IUAFRigVMVariableInterface* VariableInterface = Cast<IUAFRigVMVariableInterface>(EditorData->FindEntry(RootName)))
												{
													const EUAFVariableScope Scope = VariableInterface->GetVariableScope();
													if (Scope == EUAFVariableScope::Local)
													{
														return false;
													}

													if (bRequireWritableScope && Scope == EUAFVariableScope::Input)
													{
														return false;
													}
												}
											}
										}

										if (TypeFilter == "" || Property == nullptr)
										{
											return true;
										}
										if (TypeFilter == "struct")
										{
											// special case for struct of any type
											return CastField<FStructProperty>(Property) != nullptr;
										}
										if (TypeFilter.Equals(TEXT("object"), ESearchCase::IgnoreCase))
										{
											// special case for objects references of any type
											if (bRequireWritableScope)
											{
												// Object outputs write hard object pointers only.
												return CastField<FObjectProperty>(Property) != nullptr && CastField<FClassProperty>(Property) == nullptr;
											}
											return CastField<FObjectPropertyBase>(Property) != nullptr;
										}
										if (TypeFilter == "double")
										{
											// special case for doubles to bind to either floats or doubles
											return Property->GetCPPType() == "float" || Property->GetCPPType() == "double" || Property->GetCPPType() == "int32";
										}
										else if (TypeFilter == "enum")
										{
											// special case for enums, to find properties of type EnumProperty or ByteProperty which have an Enum

											if (const FEnumProperty* EnumProperty = CastField<const FEnumProperty>(Property))
											{
												return true;
											}
											else if (const FByteProperty* ByteProperty = CastField<const FByteProperty>(Property))
											{
												return ByteProperty->Enum != nullptr;
											}
											return false;
										}
										else if (TypeFilter == "bool")
										{
											// special case for bools, because CPPType == "bool" doesn't catch: uint8 bBool : 1

											if (const FBoolProperty* BoolProperty = CastField<const FBoolProperty>(Property))
											{
												return true;
											}
											return false;
										}

										const FString CPPType = Property->GetCPPType();

										return CPPType == TypeFilter || CPPType == AlternateTypeFilter;
									};

								// allow struct bindings to bind context structs directly
								Args.OnCanBindToContextStructWithIndex = FOnCanBindToContextStructWithIndex::CreateLambda([TypeFilter](UStruct* StructType, int32 StructIndex)
									{
										if (StructType)
										{
											if (TypeFilter == "struct" && !StructType->IsChildOf(UObject::StaticClass()))
											{
												// struct bindings can bind any type of struct
												return true;
											}
											else
											{
												const FString CPPName = StructType->GetPrefixCPP() + StructType->GetName();
												return CPPName == TypeFilter;
											}
										}
										return false;
									});

								Args.OnCanBindPropertyWithBindingChain = FOnCanBindPropertyWithBindingChain::CreateLambda(CanBindProperty);

								Args.OnCanBindFunction = FOnCanBindFunction::CreateLambda([CanBindProperty](UFunction* Function)
									{
										if (Function->NumParms != 1)
										{
											// only allow binding object member functions which have no parameters
											return false;
										}

										if (FProperty* ReturnProperty = Function->GetReturnProperty())
										{
											return CanBindProperty(ReturnProperty, {});
										}

										return false;
									});

								Args.OnCanBindToClass = FOnCanBindToClass::CreateLambda([](UClass* InClass)
									{
										return true;
									});

								Args.OnCanBindToSubObjectClass = FOnCanBindToSubObjectClass::CreateLambda([](UClass* InClass)
									{
										// CanBindToSubObjectClass does the opposite of what it's name says.  True means don't allow bindings
										// don't allow binding to any object propertoes (forcing use of thread safe functions to access objects)
										return true;
									});

								Args.OnCanAcceptPropertyOrChildrenWithBindingChain = FOnCanAcceptPropertyOrChildrenWithBindingChain::CreateLambda([](FProperty* InProperty, TConstArrayView<FBindingChainElement> BindingChain)
									{
										// Make only blueprint visible properties visible for binding.
										return true;// InProperty->HasAnyPropertyFlags(CPF_BlueprintVisible);
									});


								Args.OnAddBinding = FOnAddBinding::CreateLambda(
									[Parameter, TransactionObject, ContextClassOwner, SharedVariables, BindingChanged](FName InPropertyName, const TArray<FBindingChainElement>& InBindingChain)
									{
										if (Parameter == nullptr)
										{
											return;
										}

										FUAFOutputPropertyBinding OutputBinding;
										if constexpr (bOutput)
										{
											if (InBindingChain.Num() < 2)
											{
												return;
											}
											TArray<FName> FieldPath;
											for (int32 Index = 2; Index < InBindingChain.Num(); ++Index)
											{
												FieldPath.Add(InBindingChain[Index].Field.GetFName());
											}
											OutputBinding = FUAFOutputPropertyBinding::Make(FAnimNextVariableReference::FromName(InBindingChain[1].Field.GetFName(), SharedVariables), FieldPath);
											// Reject before the transaction so a failed pick leaves the existing parameter alone.
											decltype(PropertyType::Output) Scratch;
											if (!FBindableOutputBase::SetResolvedBinding(decltype(PropertyType::Output)::StaticStruct(), Scratch, OutputBinding))
											{
												return;
											}
										}

										const FScopedTransaction Transaction(NSLOCTEXT("ContextPropertyWidget", "Change Property Binding", "Change Property Binding"));
										TransactionObject->Modify(true);

										if (!Parameter->GetPtr<PropertyType>())
										{
											Parameter->InitializeAs(PropertyType::StaticStruct());
										}

										PropertyType& Property = Parameter->GetMutable<PropertyType>();
										if constexpr (bOutput)
										{
											FBindableOutputBase::SetResolvedBinding(decltype(Property.Output)::StaticStruct(), Property.Output, OutputBinding);
										}
										else
										{
											Property.Variable = FAnimNextVariableReference::FromName(InBindingChain.Last().Field.GetFName(), SharedVariables);
										}
										TransactionObject->PostEditChange();

										// Columns whose row values are typed from the binding, such as the
										// Output Struct column, re-type them from here.
										if (BindingChanged)
										{
											BindingChanged();
										}
									});

								const IPropertyAccessEditor& PropertyAccessEditor = IModularFeatures::Get().GetModularFeature<IPropertyAccessEditor>("PropertyAccessEditor");

								// The picked property is turned into a by-name variable reference. Internal and Input
								// variables both resolve through the runtime chain.
								if (InternalStruct)
								{
									// These sections cause a crash in the menu system for some reason.  Temporarily disabling them JIRA: UE-391593
									// MenuBuilder.BeginSection(NAME_None, LOCTEXT("InternalVariablesSection", "Internal"));
									PropertyAccessEditor.FillPropertyMenu(MenuBuilder, Args, NAME_None, InternalStruct, BindingChain);
									// MenuBuilder.EndSection();
								}
								if (OutputStruct)
								{
									PropertyAccessEditor.FillPropertyMenu(MenuBuilder, Args, NAME_None, OutputStruct, BindingChain);
								}
								if (InputStruct && !bOutput)
								{
									// MenuBuilder.BeginSection(NAME_None, LOCTEXT("InputVariablesSection", "Input"));
									PropertyAccessEditor.FillPropertyMenu(MenuBuilder, Args, NAME_None, InputStruct, BindingChain);
									// MenuBuilder.EndSection();
								}
							}
						));
				}
			}
		}
	}

	void CreateUAFFloatPropertyMenus(UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged, UE::ChooserEditor::EChooserParameterAccess Access)
	{
		if (Access == UE::ChooserEditor::EChooserParameterAccess::Write)
		{
			CreateUAFVariableMenus<FUAFFloatOutputParameter>("double", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged), /* bRequireWritableScope */ true);
		}
		else
		{
			CreateUAFVariableMenus<FFloatAnimProperty>("double", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged));
		}
	}

	void CreateUAFNamePropertyMenus(UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged, UE::ChooserEditor::EChooserParameterAccess Access)
	{
		if (Access == UE::ChooserEditor::EChooserParameterAccess::Write)
		{
			CreateUAFVariableMenus<FUAFNameOutputParameter>("FName", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged), /* bRequireWritableScope */ true);
		}
		else
		{
			CreateUAFVariableMenus<FNameAnimProperty>("FName", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged));
		}
	}

	void CreateUAFBoolPropertyMenus(UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged, UE::ChooserEditor::EChooserParameterAccess Access)
	{
		if (Access == UE::ChooserEditor::EChooserParameterAccess::Write)
		{
			CreateUAFVariableMenus<FUAFBoolOutputParameter>("bool", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged), /* bRequireWritableScope */ true);
		}
		else
		{
			CreateUAFVariableMenus<FBoolAnimProperty>("bool", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged));
		}
	}

	void CreateUAFEnumPropertyMenus(UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged, UE::ChooserEditor::EChooserParameterAccess Access)
	{
		if (Access == UE::ChooserEditor::EChooserParameterAccess::Write)
		{
			CreateUAFVariableMenus<FUAFEnumOutputParameter>("enum", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged), /* bRequireWritableScope */ true);
		}
		else
		{
			CreateUAFVariableMenus<FEnumAnimProperty>("enum", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged));
		}
	}

	void CreateUAFObjectPropertyMenus(UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged, UE::ChooserEditor::EChooserParameterAccess Access)
	{
		if (Access == UE::ChooserEditor::EChooserParameterAccess::Write)
		{
			CreateUAFVariableMenus<FUAFObjectOutputParameter>("Object", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged), /* bRequireWritableScope */ true);
		}
		else
		{
			CreateUAFVariableMenus<FObjectAnimProperty>("Object", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged));
		}
	}

	void CreateUAFStructPropertyMenus(UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged)
	{
		CreateUAFVariableMenus<FStructAnimProperty>("struct", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged), /* bRequireWritableScope */ true);
	}

	void CreateUAFProxyTablePropertyMenus(UObject* TransactionObject, const IHasContextClass* ContextClassOwner, FInstancedStruct* Parameter, FMenuBuilder& MenuBuilder, TFunction<void()> BindingChanged)
	{
		CreateUAFVariableMenus<FProxyTableAnimProperty>("UProxyTable*", TransactionObject, ContextClassOwner, Parameter, MenuBuilder, MoveTemp(BindingChanged));
	}

	void RegisterVariableMenus()
	{
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterParameterMenuCreator(FChooserParameterFloatBase::StaticStruct(), CreateUAFFloatPropertyMenus);
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterParameterMenuCreator(FChooserParameterNameBase::StaticStruct(), CreateUAFNamePropertyMenus);
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterParameterMenuCreator(FChooserParameterBoolBase::StaticStruct(), CreateUAFBoolPropertyMenus);
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterParameterMenuCreator(FChooserParameterEnumBase::StaticStruct(), CreateUAFEnumPropertyMenus);
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterParameterMenuCreator(FChooserParameterObjectBase::StaticStruct(), CreateUAFObjectPropertyMenus);
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterParameterMenuCreator(FChooserParameterStructBase::StaticStruct(), CreateUAFStructPropertyMenus);
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterParameterMenuCreator(FChooserParameterProxyTableBase::StaticStruct(), CreateUAFProxyTablePropertyMenus);
	}
}

#undef LOCTEXT_NAMESPACE
