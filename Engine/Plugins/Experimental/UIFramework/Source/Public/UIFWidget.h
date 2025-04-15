// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/Widget.h"
#include "MVVMViewModelBase.h"
#include "Types/UIFParentWidget.h"
#include "Types/UIFWidgetId.h"

#include "UIFWidget.generated.h"

struct FStreamableHandle;
template <typename ObjectType> class TNonNullPtr;

class FObjectInitializer;
class FUIFrameworkModule;
class IUIFrameworkWidgetTreeOwner;
class UUIFrameworkWidget;
struct FUIFrameworkWidgetTree;

/**
 *
 */
UINTERFACE(MinimalAPI)
class UUIFrameworkWidgetWrapperInterface : public UInterface
{
	GENERATED_BODY()
};

class IUIFrameworkWidgetWrapperInterface
{
	GENERATED_BODY()
};

/**
 * 
 */
UCLASS(Abstract, BlueprintType)
class UIFRAMEWORK_API UUIFrameworkWidget : public UMVVMViewModelBase
{
	GENERATED_BODY()

	friend FUIFrameworkModule;
	friend FUIFrameworkWidgetTree;

public:
	UUIFrameworkWidget() = default;
	UUIFrameworkWidget(const FObjectInitializer& ObjectInitializer);

private:
	UPROPERTY(BlueprintReadWrite, ReplicatedUsing = "OnRep_IsEnabled", Getter = "IsEnabled", Setter="SetEnabled", Category = "UI Framework", meta = (AllowPrivateAccess = "true"))
	bool bIsEnabled = true;

	UPROPERTY(BlueprintReadWrite, ReplicatedUsing = "OnRep_Visibility", Getter, Setter = "SetVisibility", Category = "UI Framework", meta = (AllowPrivateAccess = "true"))
	ESlateVisibility Visibility = ESlateVisibility::Visible;

	UPROPERTY(BlueprintReadWrite, Getter = "IsHitTestVisible", Setter = "SetHitTestVisible", Category = "UI Framework", meta = (AllowPrivateAccess = "true"))
	bool bIsHitTestVisible = true;

	UPROPERTY(BlueprintReadWrite, ReplicatedUsing = "OnRep_RenderOpacity", Getter, Setter, Category = "UI Framework", meta = (AllowPrivateAccess = "true"))
	double RenderOpacity = 1.0;

public:
	//~ Begin UObject
	virtual bool IsSupportedForNetworking() const override
	{
		return true;
	}
	virtual int32 GetFunctionCallspace(UFunction* Function, FFrame* Stack) override;
	virtual bool CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack) override;
	//~ End UObject

	// Gets the controller that owns the widget
	template <class T = APlayerController>
	T* GetPlayerController() const
	{
		static_assert(TPointerIsConvertibleFromTo<T, APlayerController>::Value, "'T' template parameter to GetPlayerController must be derived from APlayerController");
		UObject* TestOuter = GetOuter();
		while (TestOuter != nullptr)
		{
			if (T* PC = Cast<T>(TestOuter))
			{
				return PC;
			}

			const AActor* OuterActor = Cast<AActor>(TestOuter);
			if (OuterActor && OuterActor->GetOwner())
			{
				TestOuter = OuterActor->GetOwner();
			}
			else
			{
				TestOuter = TestOuter->GetOuter();
			}
		}
		return nullptr;
	}

	TScriptInterface<IUIFrameworkWidgetWrapperInterface> AuthorityGetWrapper() const
	{
		return AuthorityWrapper;
	}

	void AuthoritySetWrapper(TScriptInterface<IUIFrameworkWidgetWrapperInterface> InWrapper)
	{
		AuthorityWrapper = InWrapper;
	}

	FUIFrameworkWidgetId GetWidgetId() const
	{
		return Id;
	}

	IUIFrameworkWidgetTreeOwner* GetWidgetTreeOwner() const
	{
		return WidgetTreeOwner;
	}

	FUIFrameworkWidgetTree* GetWidgetTree() const;

	TSoftClassPtr<UWidget> GetUMGWidgetClass() const
	{
		return WidgetClass;
	}

	//~ Authority functions
	FUIFrameworkParentWidget AuthorityGetParent() const
	{
		return AuthorityParent;
	}

	virtual void AuthorityForEachChildren(const TFunctionRef<void(UUIFrameworkWidget*)>& Func)
	{
	}

	//~ Local functions
	virtual bool LocalIsReplicationReady() const
	{
		return true;
	}

	UWidget* LocalGetUMGWidget() const
	{
		return LocalUMGWidget;
	}

	// Can be used instead of manually calling LocalIsReplicationReady() and AsyncLoadWidgetClass()
	UWidget* LocalGetOrCreateUMGWidgetIfReady();

	TSharedPtr<FStreamableHandle> AsyncLoadWidgetClass();

	void LocalCreateUMGWidget(IUIFrameworkWidgetTreeOwner* Owner, bool* bDidCreateWidgetPtr = nullptr);
	virtual void LocalAddChild(FUIFrameworkWidgetId ChildId);
	void LocalDestroyUMGWidget();

	//~ Properties
	ESlateVisibility GetVisibility() const;
	void SetVisibility(ESlateVisibility InVisibility);

	bool IsEnabled() const;
	void SetEnabled(bool bEnabled);

	bool IsHitTestVisible() const;
	void SetHitTestVisible(bool bInHitTestVisible);

	double GetRenderOpacity() const;
	void SetRenderOpacity(double InRenderOpacity);

protected:
	virtual void AuthorityRemoveChild(UUIFrameworkWidget* Widget)
	{
	}
	virtual void AuthorityOnWidgetTreeOwnerChanged()
	{
	}
	virtual void LocalOnUMGWidgetCreated()
	{
	}

	void ForceNetUpdate();

private:
	UFUNCTION()
	void OnRep_IsEnabled();
	UFUNCTION()
	void OnRep_Visibility();
	UFUNCTION()
	void OnRep_RenderOpacity();

	void AuthoritySetWidgetTreeOwner(IUIFrameworkWidgetTreeOwner* InWidgetTreeOwner)
	{
		if (WidgetTreeOwner != InWidgetTreeOwner)
		{
			WidgetTreeOwner = InWidgetTreeOwner;
			AuthorityOnWidgetTreeOwnerChanged();
		}
	}

protected:
	UPROPERTY(BlueprintReadOnly, Replicated, EditDefaultsOnly, Category = "UI Framework")
	TSoftClassPtr<UWidget> WidgetClass; // todo: make this private and use a constructor argument

private:
	//~ Authority and Local
	UPROPERTY(Replicated, Transient, DuplicateTransient)
	FUIFrameworkWidgetId Id;

	//~ Authority
	UPROPERTY(Transient)
	TScriptInterface<IUIFrameworkWidgetWrapperInterface> AuthorityWrapper;

	//~ Authority and Local
	IUIFrameworkWidgetTreeOwner* WidgetTreeOwner = nullptr;

	//~ AuthorityOnly
	UPROPERTY(Transient)
	FUIFrameworkParentWidget AuthorityParent;
	
	//~ LocalOnly
	UPROPERTY(Transient)
	TObjectPtr<UWidget> LocalUMGWidget;

	TSharedPtr<FStreamableHandle> WidgetClassStreamableHandle;
};
