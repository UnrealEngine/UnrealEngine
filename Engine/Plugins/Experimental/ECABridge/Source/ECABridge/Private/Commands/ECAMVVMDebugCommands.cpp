// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECAMVVMDebugCommands.h"

REGISTER_ECA_COMMAND(FECACommand_GetViewmodelValues);
REGISTER_ECA_COMMAND(FECACommand_ListLiveViewmodels);
#include "MVVMSubsystem.h"
#include "View/MVVMView.h"
#include "MVVMViewModelBase.h"
#include "Blueprint/UserWidget.h"
#include "Editor.h"
#include "UObject/UObjectIterator.h"

//------------------------------------------------------------------------------
// Helper: Serialize a single ViewModel's property values to JSON
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetViewmodelValues::SerializeViewModel(
	UObject* VM,
	const TSet<FName>& PropertyFilter,
	bool bFieldNotifyOnly)
{
	if (!VM) return nullptr;

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("class"), VM->GetClass()->GetName());
	Result->SetStringField(TEXT("path"), VM->GetPathName());
	Result->SetStringField(TEXT("outer"), VM->GetOuter() ? VM->GetOuter()->GetName() : TEXT("None"));

	// Collect FieldNotify property names
	TSet<FName> NotifyFields;
	if (INotifyFieldValueChanged* Notifiable = Cast<INotifyFieldValueChanged>(VM))
	{
		const UE::FieldNotification::IClassDescriptor& Descriptor =
			Notifiable->GetFieldNotificationDescriptor();
		Descriptor.ForEachField(VM->GetClass(),
			[&NotifyFields](UE::FieldNotification::FFieldId FieldId) -> bool
			{
				NotifyFields.Add(FieldId.GetName());
				return true;
			});
	}

	// Enumerate all BlueprintVisible properties
	TArray<TSharedPtr<FJsonValue>> PropsArray;
	for (TFieldIterator<FProperty> It(VM->GetClass()); It; ++It)
	{
		FProperty* Prop = *It;

		// Skip non-BlueprintVisible unless it's a FieldNotify property
		bool bIsFieldNotify = NotifyFields.Contains(Prop->GetFName());
		if (!Prop->HasAllPropertyFlags(CPF_BlueprintVisible) && !bIsFieldNotify)
		{
			continue;
		}

		// Apply field_notify_only filter
		if (bFieldNotifyOnly && !bIsFieldNotify)
		{
			continue;
		}

		// Apply property name filter
		if (PropertyFilter.Num() > 0 && !PropertyFilter.Contains(Prop->GetFName()))
		{
			continue;
		}

		TSharedPtr<FJsonObject> PropObj = MakeShared<FJsonObject>();
		PropObj->SetStringField(TEXT("name"), Prop->GetName());
		PropObj->SetStringField(TEXT("type"), Prop->GetCPPType());
		PropObj->SetBoolField(TEXT("field_notify"), bIsFieldNotify);

		// Read the live value
		FString ValueStr;
		const void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(VM);
		Prop->ExportText_Direct(ValueStr, ValuePtr, ValuePtr, nullptr, PPF_None);
		PropObj->SetStringField(TEXT("value"), ValueStr);

		if (Prop->HasAllPropertyFlags(CPF_BlueprintReadOnly))
		{
			PropObj->SetBoolField(TEXT("read_only"), true);
		}

		PropsArray.Add(MakeShared<FJsonValueObject>(PropObj));
	}

	// Check for UFUNCTION-based FieldNotify getters (no property counterpart)
	TArray<TSharedPtr<FJsonValue>> FuncGettersArray;
	for (const FName& FieldName : NotifyFields)
	{
		if (VM->GetClass()->FindPropertyByName(FieldName) == nullptr)
		{
			UFunction* Func = VM->GetClass()->FindFunctionByName(FieldName);
			if (Func)
			{
				TSharedPtr<FJsonObject> FuncObj = MakeShared<FJsonObject>();
				FuncObj->SetStringField(TEXT("name"), FieldName.ToString());
				FuncObj->SetStringField(TEXT("type"), TEXT("function_getter"));
				FuncObj->SetBoolField(TEXT("field_notify"), true);

				// Only invoke const/pure getters — no side effects from a debug tool
				FProperty* ReturnProp = Func->GetReturnProperty();
				bool bSafeToInvoke = ReturnProp && Func->NumParms <= 1
					&& (Func->HasAnyFunctionFlags(FUNC_Const) || Func->HasAnyFunctionFlags(FUNC_BlueprintPure));
				if (bSafeToInvoke)
				{
					uint8* ParamBuffer = (uint8*)FMemory_Alloca(Func->ParmsSize);
					FMemory::Memzero(ParamBuffer, Func->ParmsSize);
					// Initialize parameter properties only (CPF_Parm) — locals may have offsets beyond ParmsSize
					for (TFieldIterator<FProperty> ParamIt(Func); ParamIt && (ParamIt->PropertyFlags & CPF_Parm); ++ParamIt)
					{
						ParamIt->InitializeValue_InContainer(ParamBuffer);
					}
					VM->ProcessEvent(Func, ParamBuffer);

					FString ReturnStr;
					const void* ReturnPtr = ReturnProp->ContainerPtrToValuePtr<void>(ParamBuffer);
					ReturnProp->ExportText_Direct(ReturnStr, ReturnPtr, ReturnPtr, nullptr, PPF_None);
					FuncObj->SetStringField(TEXT("value"), ReturnStr);
					FuncObj->SetStringField(TEXT("return_type"), ReturnProp->GetCPPType());

					// Destroy parameter properties only
					for (TFieldIterator<FProperty> ParamIt(Func); ParamIt && (ParamIt->PropertyFlags & CPF_Parm); ++ParamIt)
					{
						ParamIt->DestroyValue_InContainer(ParamBuffer);
					}
				}
				else
				{
					FuncObj->SetStringField(TEXT("value"),
						!ReturnProp ? TEXT("<no return value>") :
						!bSafeToInvoke ? TEXT("<not const/pure - skipped for safety>") :
						TEXT("<function with params - cannot auto-invoke>"));
				}

				FuncGettersArray.Add(MakeShared<FJsonValueObject>(FuncObj));
			}
		}
	}

	Result->SetArrayField(TEXT("properties"), PropsArray);
	if (FuncGettersArray.Num() > 0)
	{
		Result->SetArrayField(TEXT("function_getters"), FuncGettersArray);
	}

	return Result;
}

//------------------------------------------------------------------------------
// Helper: Serialize all ViewModels attached to a live UserWidget
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetViewmodelValues::SerializeWidgetViewModels(
	UUserWidget* Widget,
	const TSet<FName>& PropertyFilter,
	bool bFieldNotifyOnly)
{
	if (!Widget) return nullptr;

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("widget_class"), Widget->GetClass()->GetName());
	Result->SetStringField(TEXT("widget_path"), Widget->GetPathName());

	UMVVMView* View = UMVVMSubsystem::GetViewFromUserWidget(Widget);
	if (!View)
	{
		Result->SetStringField(TEXT("error"), TEXT("No UMVVMView extension found on this widget"));
		return Result;
	}

	TArray<TSharedPtr<FJsonValue>> VMArray;
	const TArrayView<const FMVVMView_Source> Sources = View->GetSources();
	for (const FMVVMView_Source& Source : Sources)
	{
		if (Source.Source)
		{
			TSharedPtr<FJsonObject> VMData = SerializeViewModel(Source.Source, PropertyFilter, bFieldNotifyOnly);
			if (VMData)
			{
				VMData->SetBoolField(TEXT("source_initialized"), Source.bSourceInitialized);
				VMData->SetBoolField(TEXT("bindings_initialized"), Source.bBindingsInitialized);
				VMArray.Add(MakeShared<FJsonValueObject>(VMData));
			}
		}
	}

	Result->SetArrayField(TEXT("viewmodels"), VMArray);
	Result->SetNumberField(TEXT("source_count"), Sources.Num());

	return Result;
}

//------------------------------------------------------------------------------
// GetViewmodelValues
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetViewmodelValues::Execute(const TSharedPtr<FJsonObject>& Params)
{
	if (!GEditor || !GEditor->PlayWorld)
	{
		return FECACommandResult::Error(TEXT("PIE is not running. Start Play-In-Editor first to inspect live ViewModels."));
	}

	FString VMClassName;
	GetStringParam(Params, TEXT("viewmodel_class"), VMClassName, false);

	FString WidgetClassName;
	GetStringParam(Params, TEXT("widget_class"), WidgetClassName, false);

	FString PropertyFilterStr;
	GetStringParam(Params, TEXT("property_filter"), PropertyFilterStr, false);

	bool bFieldNotifyOnly = false;
	GetBoolParam(Params, TEXT("field_notify_only"), bFieldNotifyOnly, false);

	if (VMClassName.IsEmpty() && WidgetClassName.IsEmpty())
	{
		return FECACommandResult::Error(TEXT("Provide either 'viewmodel_class' or 'widget_class' parameter."));
	}

	// Parse property filter
	TSet<FName> PropertyFilter;
	if (!PropertyFilterStr.IsEmpty())
	{
		TArray<FString> FilterParts;
		PropertyFilterStr.ParseIntoArray(FilterParts, TEXT(","));
		for (const FString& Part : FilterParts)
		{
			PropertyFilter.Add(FName(*Part.TrimStartAndEnd()));
		}
	}

	TSharedPtr<FJsonObject> ResultObj = MakeResult();
	TArray<TSharedPtr<FJsonValue>> InstancesArray;

	if (!VMClassName.IsEmpty())
	{
		int32 FoundCount = 0;
		for (FThreadSafeObjectIterator It(UMVVMViewModelBase::StaticClass()); It; ++It)
		{
			UObject* Obj = *It;
			if (Obj->GetClass()->GetName().Contains(VMClassName))
			{
				UWorld* ObjWorld = Obj->GetWorld();
				if (ObjWorld && ObjWorld == GEditor->PlayWorld)
				{
					TSharedPtr<FJsonObject> VMData = SerializeViewModel(Obj, PropertyFilter, bFieldNotifyOnly);
					if (VMData)
					{
						InstancesArray.Add(MakeShared<FJsonValueObject>(VMData));
						FoundCount++;
					}
				}
			}
		}
		ResultObj->SetStringField(TEXT("query_type"), TEXT("viewmodel_class"));
		ResultObj->SetStringField(TEXT("query_value"), VMClassName);
		ResultObj->SetNumberField(TEXT("instances_found"), FoundCount);
	}
	else if (!WidgetClassName.IsEmpty())
	{
		int32 FoundCount = 0;
		for (FThreadSafeObjectIterator It(UUserWidget::StaticClass()); It; ++It)
		{
			UUserWidget* Widget = Cast<UUserWidget>(*It);
			if (!Widget) { continue; }
			if (Widget->GetClass()->GetName().Contains(WidgetClassName))
			{
				UWorld* WidgetWorld = Widget->GetWorld();
				if (WidgetWorld && WidgetWorld == GEditor->PlayWorld)
				{
					TSharedPtr<FJsonObject> WidgetData = SerializeWidgetViewModels(Widget, PropertyFilter, bFieldNotifyOnly);
					if (WidgetData)
					{
						InstancesArray.Add(MakeShared<FJsonValueObject>(WidgetData));
						FoundCount++;
					}
				}
			}
		}
		ResultObj->SetStringField(TEXT("query_type"), TEXT("widget_class"));
		ResultObj->SetStringField(TEXT("query_value"), WidgetClassName);
		ResultObj->SetNumberField(TEXT("instances_found"), FoundCount);
	}

	ResultObj->SetArrayField(TEXT("instances"), InstancesArray);
	return FECACommandResult::Success(ResultObj);
}

//------------------------------------------------------------------------------
// ListLiveViewmodels
//------------------------------------------------------------------------------

FECACommandResult FECACommand_ListLiveViewmodels::Execute(const TSharedPtr<FJsonObject>& Params)
{
	if (!GEditor || !GEditor->PlayWorld)
	{
		return FECACommandResult::Error(TEXT("PIE is not running. Start Play-In-Editor first."));
	}

	FString ClassFilter;
	GetStringParam(Params, TEXT("class_filter"), ClassFilter, false);

	TSharedPtr<FJsonObject> ResultObj = MakeResult();
	TArray<TSharedPtr<FJsonValue>> VMsArray;

	for (FThreadSafeObjectIterator It(UMVVMViewModelBase::StaticClass()); It; ++It)
	{
		UObject* Obj = *It;

		UWorld* ObjWorld = Obj->GetWorld();
		if (!ObjWorld || ObjWorld != GEditor->PlayWorld)
		{
			continue;
		}

		FString ClassName = Obj->GetClass()->GetName();
		if (!ClassFilter.IsEmpty() && !ClassName.Contains(ClassFilter))
		{
			continue;
		}

		TSharedPtr<FJsonObject> VMObj = MakeShared<FJsonObject>();
		VMObj->SetStringField(TEXT("class"), ClassName);
		VMObj->SetStringField(TEXT("path"), Obj->GetPathName());
		VMObj->SetStringField(TEXT("outer"), Obj->GetOuter() ? Obj->GetOuter()->GetName() : TEXT("None"));

		int32 PropertyCount = 0;
		int32 NotifyCount = 0;
		for (TFieldIterator<FProperty> PropIt(Obj->GetClass()); PropIt; ++PropIt)
		{
			if (PropIt->HasAllPropertyFlags(CPF_BlueprintVisible))
			{
				PropertyCount++;
			}
		}

		if (INotifyFieldValueChanged* Notifiable = Cast<INotifyFieldValueChanged>(Obj))
		{
			const UE::FieldNotification::IClassDescriptor& Desc =
				Notifiable->GetFieldNotificationDescriptor();
			Desc.ForEachField(Obj->GetClass(),
				[&NotifyCount](UE::FieldNotification::FFieldId) -> bool
				{
					NotifyCount++;
					return true;
				});
		}

		VMObj->SetNumberField(TEXT("property_count"), PropertyCount);
		VMObj->SetNumberField(TEXT("field_notify_count"), NotifyCount);

		VMsArray.Add(MakeShared<FJsonValueObject>(VMObj));
	}

	ResultObj->SetArrayField(TEXT("viewmodels"), VMsArray);
	ResultObj->SetNumberField(TEXT("total_count"), VMsArray.Num());

	// Also list live Views (widgets with MVVM bindings)
	TArray<TSharedPtr<FJsonValue>> ViewsArray;
	for (FThreadSafeObjectIterator It(UMVVMView::StaticClass()); It; ++It)
	{
		UMVVMView* View = CastChecked<UMVVMView>(*It);
		UUserWidget* OwnerWidget = View->GetOuterUUserWidget();
		if (!OwnerWidget)
		{
			continue;
		}

		UWorld* WidgetWorld = OwnerWidget->GetWorld();
		if (!WidgetWorld || WidgetWorld != GEditor->PlayWorld)
		{
			continue;
		}

		FString WidgetClassName = OwnerWidget->GetClass()->GetName();
		if (!ClassFilter.IsEmpty() && !WidgetClassName.Contains(ClassFilter))
		{
			continue;
		}

		TSharedPtr<FJsonObject> ViewObj = MakeShared<FJsonObject>();
		ViewObj->SetStringField(TEXT("widget_class"), WidgetClassName);
		ViewObj->SetStringField(TEXT("widget_path"), OwnerWidget->GetPathName());
		ViewObj->SetNumberField(TEXT("source_count"), View->GetSources().Num());

		TArray<TSharedPtr<FJsonValue>> SourceNames;
		for (const FMVVMView_Source& Source : View->GetSources())
		{
			if (Source.Source)
			{
				SourceNames.Add(MakeShared<FJsonValueString>(Source.Source->GetClass()->GetName()));
			}
		}
		ViewObj->SetArrayField(TEXT("viewmodel_classes"), SourceNames);

		ViewsArray.Add(MakeShared<FJsonValueObject>(ViewObj));
	}

	ResultObj->SetArrayField(TEXT("views"), ViewsArray);
	ResultObj->SetNumberField(TEXT("view_count"), ViewsArray.Num());

	return FECACommandResult::Success(ResultObj);
}
