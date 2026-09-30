// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialToolset.h"

#include "AssetRegistry/AssetData.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Factories/MaterialFactoryNew.h"
#include "Factories/MaterialFunctionFactoryNew.h"
#include "Factories/MaterialParameterCollectionFactoryNew.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComment.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionParameter.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialParameterCollection.h"
#include "ToolsetRegistry/AssetHelpers.h"
#include "ToolsetRegistry/ToolsetLibrary.h"

DEFINE_LOG_CATEGORY_STATIC(LogMaterialToolset, Log, All);

// -----------------------------------------------------------------------------
// Asset creation
// -----------------------------------------------------------------------------

UMaterial* UMaterialToolset::CreateMaterial(const FString& FolderPath, const FString& AssetName)
{
	UMaterialFactoryNew* Factory = NewObject<UMaterialFactoryNew>();
	return Cast<UMaterial>(
		UE::ToolsetRegistry::CreateAsset(FolderPath, AssetName, UMaterial::StaticClass(), Factory));
}

UMaterialFunction* UMaterialToolset::CreateFunction(const FString& FolderPath, const FString& AssetName)
{
	UMaterialFunctionFactoryNew* Factory = NewObject<UMaterialFunctionFactoryNew>();
	return Cast<UMaterialFunction>(
		UE::ToolsetRegistry::CreateAsset(FolderPath, AssetName, UMaterialFunction::StaticClass(), Factory));
}

UMaterialParameterCollection* UMaterialToolset::CreateParameterCollection(const FString& FolderPath, const FString& AssetName)
{
	UMaterialParameterCollectionFactoryNew* Factory = NewObject<UMaterialParameterCollectionFactoryNew>();
	return Cast<UMaterialParameterCollection>(UE::ToolsetRegistry::CreateAsset(
		FolderPath, AssetName, UMaterialParameterCollection::StaticClass(), Factory));
}

// -----------------------------------------------------------------------------
// Graph editing (Material or MaterialFunction)
// -----------------------------------------------------------------------------

TArray<FSoftClassPath> UMaterialToolset::ListExpressionClasses(UObject* MaterialOrFunction, const FString& Search)
{
	const TArray<FSoftClassPath> AllDerived = UToolsetLibrary::GetDerivedClasses(UMaterialExpression::StaticClass());
	const TArray<FSoftClassPath> Derived = Dispatch<TArray<FSoftClassPath>>(
		MaterialOrFunction,
		[&AllDerived](UMaterial*)
		{
			// FunctionInput and FunctionOutput are only valid inside a MaterialFunction; adding
			// them to a Material causes a compile error.
			TArray<FSoftClassPath> Filtered;
			for (const FSoftClassPath& ClassPath : AllDerived)
			{
				if (!IsFunctionOnlyExpression(ClassPath.ResolveClass()))
				{
					Filtered.Add(ClassPath);
				}
			}
			return Filtered;
		},
		[&AllDerived](UMaterialFunction*) { return AllDerived; }
	).Get({});

	if (Search.IsEmpty())
	{
		return Derived;
	}
	return Derived.FilterByPredicate([&Search](const FSoftClassPath& ClassPath)
	{
		return ClassPath.ToString().Contains(Search, ESearchCase::IgnoreCase);
	});
}

UMaterialExpression* UMaterialToolset::AddExpression(UObject* MaterialOrFunction, UClass* ExpressionClass, int32 X, int32 Y)
{
	if (!ExpressionClass || !ExpressionClass->IsChildOf(UMaterialExpression::StaticClass()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s is not a MaterialExpression subclass."),
			ExpressionClass ? *ExpressionClass->GetName() : TEXT("null")));
		return nullptr;
	}
	if (Cast<UMaterial>(MaterialOrFunction) && IsFunctionOnlyExpression(ExpressionClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s can only be added to a MaterialFunction."), *ExpressionClass->GetName()));
		return nullptr;
	}

	const TSubclassOf<UMaterialExpression> TypedClass = ExpressionClass;
	const TOptional<UMaterialExpression*> Dispatched = Dispatch<UMaterialExpression*>(
		MaterialOrFunction,
		[&TypedClass, X, Y](UMaterial* Material)
		{
			return UMaterialEditingLibrary::CreateMaterialExpression(Material, TypedClass, X, Y);
		},
		[&TypedClass, X, Y](UMaterialFunction* Function)
		{
			return UMaterialEditingLibrary::CreateMaterialExpressionInFunction(Function, TypedClass, X, Y);
		});
	if (!Dispatched.IsSet())
	{
		return nullptr; // Invalid graph type; Dispatch already raised.
	}
	UMaterialExpression* Expression = *Dispatched;
	if (!Expression)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to create expression of type %s."), *ExpressionClass->GetName()));
		return nullptr;
	}
	RefreshEditor(MaterialOrFunction);
	return Expression;
}

void UMaterialToolset::DeleteExpression(UObject* MaterialOrFunction, UMaterialExpression* Expression)
{
	if (!Expression)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Expression must not be null."));
		return;
	}
	if (!DispatchVoid(MaterialOrFunction,
		[Expression](UMaterial* Material) { UMaterialEditingLibrary::DeleteMaterialExpression(Material, Expression); },
		[Expression](UMaterialFunction* Function) { UMaterialEditingLibrary::DeleteMaterialExpressionInFunction(Function, Expression); }))
	{
		return; // Invalid graph type; DispatchVoid already raised.
	}
	RefreshEditor(MaterialOrFunction);
}

TArray<UMaterialExpression*> UMaterialToolset::GetExpressions(UObject* MaterialOrFunction)
{
	return GetGraphExpressions(MaterialOrFunction);
}

void UMaterialToolset::UpdateComment(UMaterialExpressionComment* CommentBox, TOptional<FString> Text, TOptional<FIntPoint> Position, TOptional<FIntPoint> Size, TOptional<FLinearColor> Color, TOptional<int32> FontSize)
{
	if (!CommentBox)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox must not be null."));
		return;
	}

	// The library writes the whole record, so fill every omitted property from the comment's
	// current state rather than making the caller read and echo them back.
	const FString NewText = Text.Get(CommentBox->Text);
	const FIntPoint NewPosition = Position.Get(FIntPoint(CommentBox->MaterialExpressionEditorX, CommentBox->MaterialExpressionEditorY));
	const FIntPoint NewSize = Size.Get(FIntPoint(CommentBox->SizeX, CommentBox->SizeY));
	const FLinearColor NewColor = Color.Get(CommentBox->CommentColor);
	const int32 NewFontSize = FontSize.Get(CommentBox->FontSize);

	bool bSuccess = false;
	FText FailureReason;
	UMaterialEditingLibrary::UpdateMaterialExpressionComment(CommentBox, NewText, NewPosition.X, NewPosition.Y, NewSize.X, NewSize.Y, NewColor, bSuccess, FailureReason, NewFontSize);
	if (!bSuccess)
	{
		UKismetSystemLibrary::RaiseScriptError(FailureReason.ToString());
		return;
	}
	RefreshEditor(CommentBox->GetOuter());
}

TArray<UMaterialExpressionComment*> UMaterialToolset::GetComments(UObject* MaterialOrFunction)
{
	TOptional<TArray<UMaterialExpressionComment*>> Comments = Dispatch<TArray<UMaterialExpressionComment*>>(MaterialOrFunction,
		[](UMaterial* Material) { return UMaterialEditingLibrary::GetMaterialExpressionComments(Material); },
		[](UMaterialFunction* Function) { return UMaterialEditingLibrary::GetMaterialFunctionExpressionComments(Function); });
	if (!Comments.IsSet())
	{
		return {}; // Invalid graph type; Dispatch already raised.
	}
	return *Comments;
}

UMaterialExpressionComment* UMaterialToolset::AddComment(UObject* MaterialOrFunction, const FString& Text, int32 X, int32 Y, int32 SizeX, int32 SizeY)
{
	FText FailureReason;
	TOptional<UMaterialExpressionComment*> Dispatched = Dispatch<UMaterialExpressionComment*>(MaterialOrFunction,
		[&](UMaterial* Material) { return UMaterialEditingLibrary::CreateMaterialExpressionComment(Material, Text, FailureReason, X, Y, SizeX, SizeY); },
		[&](UMaterialFunction* Function) { return UMaterialEditingLibrary::CreateMaterialExpressionCommentInFunction(Function, Text, FailureReason, X, Y, SizeX, SizeY); });
	if (!Dispatched.IsSet())
	{
		return nullptr; // Invalid graph type; Dispatch already raised.
	}
	UMaterialExpressionComment* NewComment = *Dispatched;
	if (!NewComment)
	{
		UKismetSystemLibrary::RaiseScriptError(FailureReason.IsEmpty()
			? TEXT("Failed to create comment box.")
			: FailureReason.ToString());
		return nullptr;
	}
	RefreshEditor(MaterialOrFunction);
	return NewComment;
}

void UMaterialToolset::DeleteComment(UObject* MaterialOrFunction, UMaterialExpressionComment* CommentBox)
{
	if (!CommentBox)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox must not be null."));
		return;
	}
	bool bSuccess = false;
	FText FailureReason;
	if (!DispatchVoid(MaterialOrFunction,
		[&](UMaterial* Material) { UMaterialEditingLibrary::DeleteMaterialExpressionComment(Material, CommentBox, bSuccess, FailureReason); },
		[&](UMaterialFunction* Function) { UMaterialEditingLibrary::DeleteMaterialExpressionCommentInFunction(Function, CommentBox, bSuccess, FailureReason); }))
	{
		return; // Invalid graph type; DispatchVoid already raised.
	}
	if (!bSuccess)
	{
		UKismetSystemLibrary::RaiseScriptError(FailureReason.ToString());
		return;
	}
	RefreshEditor(MaterialOrFunction);
}

TArray<int32> UMaterialToolset::GetCommentBounds(UMaterialExpressionComment* CommentBox)
{
	if (!CommentBox)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox must not be null."));
		return {};
	}
	int32 X = 0;
	int32 Y = 0;
	int32 SizeX = 0;
	int32 SizeY = 0;
	UMaterialEditingLibrary::GetMaterialExpressionCommentBounds(CommentBox, X, Y, SizeX, SizeY);
	return { X, Y, SizeX, SizeY };
}

void UMaterialToolset::LayoutExpressions(UObject* MaterialOrFunction)
{
	if (!DispatchVoid(MaterialOrFunction,
		[](UMaterial* Material) { UMaterialEditingLibrary::LayoutMaterialExpressions(Material); },
		[](UMaterialFunction* Function) { UMaterialEditingLibrary::LayoutMaterialFunctionExpressions(Function); }))
	{
		return; // Invalid graph type; DispatchVoid already raised.
	}
	MaterialOrFunction->MarkPackageDirty();
	RefreshEditor(MaterialOrFunction);
}

// -----------------------------------------------------------------------------
// Parameter groups (Material or MaterialFunction)
// -----------------------------------------------------------------------------

TArray<FString> UMaterialToolset::ListParameterGroups(UObject* MaterialOrFunction)
{
	TSet<FString> Groups;
	for (UMaterialExpression* Expr : GetGraphExpressions(MaterialOrFunction))
	{
		if (const UMaterialExpressionParameter* Param = Cast<UMaterialExpressionParameter>(Expr))
		{
			if (!Param->Group.IsNone())
			{
				Groups.Add(Param->Group.ToString());
			}
		}
	}
	TArray<FString> Result = Groups.Array();
	Result.Sort();
	return Result;
}

void UMaterialToolset::RenameParameterGroup(UObject* MaterialOrFunction, const FString& OldName, const FString& NewName)
{
	if (NewName.IsEmpty() || NewName == TEXT("None"))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("\"%s\" is not a valid parameter group name."), *NewName));
		return;
	}
	const TOptional<bool> bRenamed = RenameGroup(MaterialOrFunction, OldName, NewName);
	if (!bRenamed.IsSet())
	{
		return; // Invalid graph type; RenameGroup already raised.
	}
	if (!*bRenamed)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Parameter group \"%s\" not found."), *OldName));
		return;
	}
	RefreshEditor(MaterialOrFunction);
}

void UMaterialToolset::DeleteParameterGroup(UObject* MaterialOrFunction, const FString& GroupName)
{
	const TOptional<bool> bRenamed = RenameGroup(MaterialOrFunction, GroupName, TEXT("None"));
	if (!bRenamed.IsSet())
	{
		return; // Invalid graph type; RenameGroup already raised.
	}
	if (!*bRenamed)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Parameter group \"%s\" not found."), *GroupName));
		return;
	}
	RefreshEditor(MaterialOrFunction);
}

TArray<FString> UMaterialToolset::GetExpressionInputNames(UMaterialExpression* Expression)
{
	if (!Expression)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Expression must not be null."));
		return {};
	}
	return UMaterialEditingLibrary::GetMaterialExpressionInputNames(Expression);
}

TArray<FString> UMaterialToolset::GetExpressionOutputNames(UMaterialExpression* Expression)
{
	if (!Expression)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Expression must not be null."));
		return {};
	}
	return UMaterialEditingLibrary::GetMaterialExpressionOutputNames(Expression);
}

void UMaterialToolset::ConnectExpressions(
	UMaterialExpression* FromExpression, const FString& FromOutputName,
	UMaterialExpression* ToExpression, const FString& ToInputName)
{
	if (!FromExpression || !ToExpression)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("FromExpression and ToExpression must not be null."));
		return;
	}
	const bool bConnected = UMaterialEditingLibrary::ConnectMaterialExpressions(
		FromExpression, FromOutputName, ToExpression, ToInputName);
	if (!bConnected)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to connect output \"%s\" on %s to input \"%s\" on %s."),
			*FromOutputName, *FromExpression->GetName(), *ToInputName, *ToExpression->GetName()));
		return;
	}
	UObject* Outer = ToExpression->GetOuter();
	Outer->MarkPackageDirty();
	RefreshEditor(Outer);
}

void UMaterialToolset::DisconnectExpressions(UMaterialExpression* ToExpression, const FString& ToInputName)
{
	if (!ToExpression)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("ToExpression must not be null."));
		return;
	}
	const bool bDisconnected = UMaterialEditingLibrary::DisconnectMaterialExpressions(ToExpression, ToInputName);
	if (!bDisconnected)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to disconnect input \"%s\" on %s. The pin may not exist or may already be disconnected."),
			*ToInputName, *ToExpression->GetName()));
		return;
	}
	UObject* Outer = ToExpression->GetOuter();
	Outer->MarkPackageDirty();
	RefreshEditor(Outer);
}

// -----------------------------------------------------------------------------
// Graph reading
// -----------------------------------------------------------------------------

TArray<FMaterialInputSource> UMaterialToolset::GetExpressionInputs(UObject* MaterialOrFunction, UMaterialExpression* Expression)
{
	if (!Expression)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Expression must not be null."));
		return {};
	}
	const TArray<FString> InputNames = UMaterialEditingLibrary::GetMaterialExpressionInputNames(Expression);
	const TOptional<TArray<UMaterialExpression*>> Sources = Dispatch<TArray<UMaterialExpression*>>(
		MaterialOrFunction,
		[Expression](UMaterial* Material) { return UMaterialEditingLibrary::GetInputsForMaterialExpression(Material, Expression); },
		[Expression](UMaterialFunction* Function) { return UMaterialEditingLibrary::GetInputsForMaterialFunctionExpression(Function, Expression); });
	if (!Sources.IsSet())
	{
		return {}; // Invalid graph type; Dispatch already raised.
	}

	// Parallel to InputNames; unwired pins come back as null.
	TArray<FMaterialInputSource> Result;
	Result.Reserve(InputNames.Num());
	for (int32 Index = 0; Index < InputNames.Num(); ++Index)
	{
		UMaterialExpression* Source = Sources->IsValidIndex(Index) ? (*Sources)[Index] : nullptr;
		FMaterialInputSource Entry;
		Entry.InputName = InputNames[Index];
		Entry.Expression = Source;
		FString OutputName;
		if (Source)
		{
			UMaterialEditingLibrary::GetInputNodeOutputNameForMaterialExpression(Expression, Source, OutputName);
		}
		Entry.OutputName = OutputName;
		Result.Add(Entry);
	}
	return Result;
}

FMaterialInputSource UMaterialToolset::GetPropertyInput(UMaterial* Material, EMaterialProperty MaterialProperty)
{
	if (!Material)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Material must not be null."));
		return FMaterialInputSource();
	}
	UMaterialExpression* Node = UMaterialEditingLibrary::GetMaterialPropertyInputNode(Material, MaterialProperty);
	FMaterialInputSource Result;
	Result.InputName = FString();
	Result.Expression = Node;
	Result.OutputName = Node
		? UMaterialEditingLibrary::GetMaterialPropertyInputNodeOutputName(Material, MaterialProperty)
		: FString();
	return Result;
}

// -----------------------------------------------------------------------------
// Material-only operations
// -----------------------------------------------------------------------------

void UMaterialToolset::ConnectToOutput(UMaterialExpression* Expression, const FString& OutputName, EMaterialProperty MaterialProperty)
{
	if (!Expression)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Expression must not be null."));
		return;
	}
	const bool bConnected = UMaterialEditingLibrary::ConnectMaterialProperty(Expression, OutputName, MaterialProperty);
	if (!bConnected)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to connect to material property %s."),
			*StaticEnum<EMaterialProperty>()->GetNameStringByValue(static_cast<int64>(MaterialProperty))));
		return;
	}
	UObject* Outer = Expression->GetOuter();
	Outer->MarkPackageDirty();
	RefreshEditor(Outer);
}

void UMaterialToolset::DisconnectFromOutput(UMaterial* Material, EMaterialProperty MaterialProperty)
{
	if (!Material)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Material must not be null."));
		return;
	}
	const bool bDisconnected = UMaterialEditingLibrary::DisconnectMaterialProperty(Material, MaterialProperty);
	if (!bDisconnected)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to disconnect material property %s. The property may already be disconnected."),
			*StaticEnum<EMaterialProperty>()->GetNameStringByValue(static_cast<int64>(MaterialProperty))));
		return;
	}
	Material->MarkPackageDirty();
	RefreshEditor(Material);
}

void UMaterialToolset::DeleteUnusedExpressions(UMaterial* Material)
{
	if (!Material)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Material must not be null."));
		return;
	}
	UMaterialEditingLibrary::DeleteUnusedExpressions(Material);
	RefreshEditor(Material);
}

void UMaterialToolset::Recompile(UObject* MaterialOrFunction)
{
	if (UMaterial* Material = Cast<UMaterial>(MaterialOrFunction))
	{
		const TArray<FString> Errors = UMaterialEditingLibrary::RecompileMaterial(Material);
		if (Errors.Num() > 0)
		{
			const TArray<UMaterialExpression*> ErrorExpressions = UMaterialEditingLibrary::GetMaterialErrorExpressions(Material);
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Material failed to compile:\n%s"),
				*FString::Join(LocalizeCompileErrors(Errors, ErrorExpressions), TEXT("\n"))));
		}
	}
	else if (UMaterialFunction* Function = Cast<UMaterialFunction>(MaterialOrFunction))
	{
		UMaterialEditingLibrary::UpdateMaterialFunction(Function);
	}
	else
	{
		RaiseInvalidGraphTypeError(MaterialOrFunction);
	}
	// RecompileMaterial mutates compilation state before reporting errors, so refresh the editor
	// view even on the compile-error path (RaiseScriptError does not stop execution here). The
	// refresh cascades to any open dependent editors on the C++ side.
	RefreshEditor(MaterialOrFunction);
}

TMap<FString, int32> UMaterialToolset::GetStatistics(UMaterialInterface* Material)
{
	if (!Material)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Material must not be null."));
		return {};
	}
	const FMaterialStatistics Stats = UMaterialEditingLibrary::GetStatistics(Material);
	return {
		{TEXT("num_pixel_shader_instructions"), Stats.NumPixelShaderInstructions},
		{TEXT("num_vertex_shader_instructions"), Stats.NumVertexShaderInstructions},
		{TEXT("num_samplers"), Stats.NumSamplers},
		{TEXT("num_pixel_texture_samples"), Stats.NumPixelTextureSamples},
		{TEXT("num_vertex_texture_samples"), Stats.NumVertexTextureSamples},
		{TEXT("num_virtual_texture_samples"), Stats.NumVirtualTextureSamples},
		{TEXT("num_uv_scalars"), Stats.NumUVScalars},
		{TEXT("num_interpolator_scalars"), Stats.NumInterpolatorScalars},
	};
}

TArray<FAssetData> UMaterialToolset::GetReferencingMaterials(UMaterialFunction* MaterialFunction)
{
	if (!MaterialFunction)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MaterialFunction must not be null."));
		return {};
	}
	TArray<FAssetData> Result;
	UMaterialEditingLibrary::GetMaterialsReferencingFunction(MaterialFunction, Result);
	return Result;
}

FString UMaterialToolset::DiffMaterial(const FString& OldAssetPath, const FString& NewAssetPath)
{
	return UE::ToolsetRegistry::DiffAssets<UMaterial>(
		OldAssetPath, NewAssetPath, [](UMaterial* Asset) { return Canonicalize(Asset); });
}

FString UMaterialToolset::DiffFunction(const FString& OldAssetPath, const FString& NewAssetPath)
{
	return UE::ToolsetRegistry::DiffAssets<UMaterialFunction>(
		OldAssetPath, NewAssetPath, [](UMaterialFunction* Asset) { return Canonicalize(Asset); });
}

// -----------------------------------------------------------------------------
// Private helpers
// -----------------------------------------------------------------------------

TArray<UMaterialExpression*> UMaterialToolset::GetGraphExpressions(UObject* MaterialOrFunction)
{
	return Dispatch<TArray<UMaterialExpression*>>(
		MaterialOrFunction,
		[](UMaterial* Material) { return UMaterialEditingLibrary::GetMaterialExpressions(Material); },
		[](UMaterialFunction* Function) { return UMaterialEditingLibrary::GetMaterialFunctionExpressions(Function); }
	).Get({});
}

TArray<FString> UMaterialToolset::LocalizeCompileErrors(const TArray<FString>& Errors, const TArray<UMaterialExpression*>& Exprs)
{
	// exprs is index-aligned with errors, mirroring the material editor's error list. An entry
	// is null for a material-level error with no owning node. When the arrays disagree in length
	// the pairing is untrustworthy, so the raw errors are returned unchanged.
	if (Exprs.Num() != Errors.Num())
	{
		return Errors;
	}
	TArray<FString> Localized;
	Localized.Reserve(Errors.Num());
	for (int32 Index = 0; Index < Errors.Num(); ++Index)
	{
		if (Exprs[Index])
		{
			Localized.Add(FString::Printf(TEXT("node '%s': %s"), *Exprs[Index]->GetPathName(), *Errors[Index]));
		}
		else
		{
			Localized.Add(Errors[Index]);
		}
	}
	return Localized;
}

TOptional<bool> UMaterialToolset::RenameGroup(UObject* MaterialOrFunction, const FString& OldName, const FString& NewName)
{
	return Dispatch<bool>(
		MaterialOrFunction,
		[&OldName, &NewName](UMaterial* Material)
		{
			return UMaterialEditingLibrary::RenameMaterialParameterGroup(Material, FName(*OldName), FName(*NewName));
		},
		[&OldName, &NewName](UMaterialFunction* Function)
		{
			return UMaterialEditingLibrary::RenameMaterialFunctionParameterGroup(Function, FName(*OldName), FName(*NewName));
		});
}

bool UMaterialToolset::IsFunctionOnlyExpression(const UClass* ExpressionClass)
{
	return ExpressionClass == UMaterialExpressionFunctionInput::StaticClass()
		|| ExpressionClass == UMaterialExpressionFunctionOutput::StaticClass();
}

void UMaterialToolset::RaiseInvalidGraphTypeError(UObject* MaterialOrFunction)
{
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("Expected a Material or MaterialFunction, got %s."),
		MaterialOrFunction ? *MaterialOrFunction->GetClass()->GetName() : TEXT("null")));
}

void UMaterialToolset::RefreshEditor(UObject* MaterialOrFunction)
{
	if (UMaterial* Material = Cast<UMaterial>(MaterialOrFunction))
	{
		UMaterialEditingLibrary::RefreshMaterialEditor(Material);
	}
	else if (UMaterialFunction* Function = Cast<UMaterialFunction>(MaterialOrFunction))
	{
		UMaterialEditingLibrary::RefreshMaterialFunctionEditor(Function);
	}
	else
	{
		UE_LOGF(LogMaterialToolset, Warning,
			"RefreshEditor: expected a Material or MaterialFunction, got %ls; editor will not be refreshed.",
			MaterialOrFunction ? *MaterialOrFunction->GetClass()->GetName() : TEXT("null"));
	}
}

TSharedPtr<FJsonValue> UMaterialToolset::Canonicalize(UObject* Asset)
{
	const TSharedRef<FJsonObject> Expressions = MakeShared<FJsonObject>();
	for (UMaterialExpression* Expr : GetGraphExpressions(Asset))
	{
		const TArray<FMaterialInputSource> Inputs = GetExpressionInputs(Asset, Expr);
		const TSharedRef<FJsonObject> ExprObject = MakeShared<FJsonObject>();
		ExprObject->SetStringField(TEXT("class"), Expr->GetClass()->GetName());
		ExprObject->SetField(TEXT("properties"),
			MakeShared<FJsonValueObject>(UE::ToolsetRegistry::CanonicalProperties(Expr)));

		TArray<TSharedPtr<FJsonValue>> InputsArray;
		InputsArray.Reserve(Inputs.Num());
		for (const FMaterialInputSource& Source : Inputs)
		{
			const TSharedRef<FJsonObject> InputObject = MakeShared<FJsonObject>();
			InputObject->SetStringField(TEXT("name"), Source.InputName);
			InputObject->SetStringField(TEXT("from"), Source.Expression ? Source.Expression->GetName() : FString());
			InputObject->SetStringField(TEXT("output"), Source.OutputName);
			InputsArray.Add(MakeShared<FJsonValueObject>(InputObject));
		}
		ExprObject->SetArrayField(TEXT("inputs"), InputsArray);
		Expressions->SetField(Expr->GetName(), MakeShared<FJsonValueObject>(ExprObject));
	}

	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetField(TEXT("properties"), MakeShared<FJsonValueObject>(UE::ToolsetRegistry::CanonicalProperties(Asset)));
	Root->SetObjectField(TEXT("expressions"), Expressions);
	return MakeShared<FJsonValueObject>(Root);
}
