// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/Widget.h"
#include "Input/UIActionBindingHandle.h"

#include "Engine/DataTable.h"
#include "CommonActionWidget.generated.h"

#define UE_API COMMONUI_API

class UCommonInputSubsystem;
enum class ECommonInputType : uint8;
struct FCommonInputActionDataBase;

class SBox;
class SImage;
class UMaterialInstanceDynamic;

/**
 * A widget that shows a platform-specific icon for the given input action.
 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UCommonActionWidget: public UWidget
{
	GENERATED_UCLASS_BODY()

public:

	//UObject interface
	UE_API virtual void Serialize(FArchive& Ar) override;
	//~ End UObject Interface
	
	/** Begin UWidget */
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;
	UE_API virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	UE_API virtual void SynchronizeProperties() override;
	/** End UWidget */
	
	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API virtual FSlateBrush GetIcon() const;

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API FText GetDisplayText() const;

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API UMaterialInstanceDynamic* GetIconDynamicMaterial();

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API virtual void SetEnhancedInputAction(UInputAction* InInputAction);

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API const UInputAction* GetEnhancedInputAction() const;

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API virtual void SetInputAction(FDataTableRowHandle InputActionRow);

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API virtual void SetInputActionBinding(FUIActionBindingHandle BindingHandle);

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API virtual void SetInputActions(TArray<FDataTableRowHandle> NewInputActions);

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API void SetIconRimBrush(FSlateBrush InIconRimBrush);

	UFUNCTION(BlueprintCallable, Category = CommonActionWidget)
	UE_API virtual bool IsHeldAction() const;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnInputMethodChanged, bool, bUsingGamepad);
	UPROPERTY(BlueprintAssignable, Category = CommonActionWidget)
	FOnInputMethodChanged OnInputMethodChanged;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnInputIconUpdated);
	UPROPERTY(BlueprintAssignable, Category = CommonActionWidget)
	FOnInputIconUpdated OnInputIconUpdated;

	/**
	 * The material to use when showing held progress, the progress will be sent using the material parameter
	 * defined by ProgressMaterialParam and the value will range from 0..1.
	 **/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CommonActionWidget)
	FSlateBrush ProgressMaterialBrush;

	/** The material parameter on ProgressMaterialBrush to update the held percentage.  This value will be 0..1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = CommonActionWidget)
	FName ProgressMaterialParam;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = CommonActionWidget)
	FSlateBrush IconRimBrush;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CommonActionWidget, Setter = SetInputIconOverrideSize)
	FVector2D InputIconOverrideSize;

#if WITH_EDITOR
	UE_API virtual const FText GetPaletteCategory() override;
#endif

	UE_API virtual void OnActionProgress(float HeldPercent);
	UE_API virtual void OnActionComplete();
	UE_API void SetProgressMaterial(const FSlateBrush& InProgressMaterialBrush, const FName& InProgressMaterialParam);
	UE_API void SetHidden(bool bAlwaysHidden);

protected:
	/**
	 * List all the input actions that this common action widget is intended to represent.  In some cases you might have multiple actions
	 * that you need to represent as a single entry in the UI.  For example - zoom, might be mouse wheel up or down, but you just need to
	 * show a single icon for Up & Down on the mouse, this solves that problem.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = CommonActionWidget, meta = (RowType = "/Script/CommonUI.CommonInputActionDataBase", TitleProperty = "RowName"))
	TArray<FDataTableRowHandle> InputActions;

	/**
	 * Input Action this common action widget is intended to represent. Optional if using EnhancedInputs
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Getter, Category = CommonActionWidget, meta = (EditCondition = "CommonInput.CommonInputSettings.IsEnhancedInputSupportEnabled", EditConditionHides))
	TObjectPtr<class UInputAction> EnhancedInputAction;

	FUIActionBindingHandle DisplayedBindingHandle;
	bool bAlwaysHideOverride = false;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FDataTableRowHandle InputActionDataRow_DEPRECATED;

	UPROPERTY(EditAnywhere, Category = "CommonActionWidget")
	FKey DesignTimeKey;
#endif

protected:
	UE_API UCommonInputSubsystem* GetInputSubsystem() const;
	UE_API const FCommonInputActionDataBase* GetInputActionData() const;

	UE_API virtual void UpdateActionWidget();

	UE_API virtual bool ShouldUpdateActionWidgetIcon() const;

	UE_API virtual void OnWidgetRebuilt() override;
	
	UE_API void UpdateBindingHandleInternal(FUIActionBindingHandle BindingHandle);

	UE_API void ListenToInputMethodChanged(bool bListen = true);
	UE_API void HandleInputMethodChanged(ECommonInputType InInputType);

	/** Registers/updates/removes this widget's per-action listener with UCommonInputSubsystem to match its current EnhancedInputAction (routed path only). */
	UE_API void RefreshInputActionMappingRegistration();

	/** Removes this widget's per-action listener from UCommonInputSubsystem, if any. */
	UE_API void UnregisterInputActionMappingListener();

	UFUNCTION()
	UE_API void OnEnhancedInputMappingsRebuilt();

	UE_API void SetInputIconOverrideSize(const FVector2D& IconOverrideSize);

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ProgressDynamicMaterial;
	
	TSharedPtr<SBox> MyKeyBox;

	TSharedPtr<SImage> MyIcon;

	TSharedPtr<SImage> MyProgressImage;

	TSharedPtr<SImage> MyIconRim;

	UPROPERTY()
	FSlateBrush Icon;


	/** Whether this widget currently wants mapping-rebuild notifications (true between OnWidgetRebuilt and ReleaseSlateResources). */
	bool bListeningToInputMappings = false;

	/** Handle for this widget's registration with UCommonInputSubsystem when routing is enabled; invalid when not registered. */
	FDelegateHandle InputActionMappingListenerHandle;

	/** The input action this widget is currently registered against, so it can unregister from the correct entry on rebind/release. */
	TWeakObjectPtr<const UInputAction> RegisteredInputActionMappingKey;
};

#undef UE_API
