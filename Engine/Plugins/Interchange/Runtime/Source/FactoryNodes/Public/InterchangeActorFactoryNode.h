// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/InterchangeFactoryBaseNode.h"

#include "InterchangeActorFactoryNode.generated.h"

UCLASS(BlueprintType)
class INTERCHANGEFACTORYNODES_API UInterchangeActorFactoryNode : public UInterchangeFactoryBaseNode
{
	GENERATED_BODY()

public:
	UInterchangeActorFactoryNode();

	virtual UClass* GetObjectClass() const override;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool GetCustomGlobalTransform(FTransform& AttributeValue) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool SetCustomGlobalTransform(const FTransform& AttributeValue, bool bAddApplyDelegate = true);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool GetCustomLocalTransform(FTransform& AttributeValue) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool SetCustomLocalTransform(const FTransform& AttributeValue, bool bAddApplyDelegate = true);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool GetCustomComponentVisibility(bool& AttributeValue) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool SetCustomComponentVisibility(bool AttributeValue, bool bAddApplyDelegate = true);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool GetCustomActorVisibility(bool& AttributeValue) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool SetCustomActorVisibility(bool AttributeValue, bool bAddApplyDelegate = true);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool GetCustomActorClassName(FString& AttributeValue) const
	{
		IMPLEMENT_NODE_ATTRIBUTE_GETTER(ActorClassName, FString);
	}

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool SetCustomActorClassName(const FString& AttributeValue)
	{
		IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(ActorClassName, FString);
	}

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool GetCustomMobility(uint8& AttributeValue) const
	{
		IMPLEMENT_NODE_ATTRIBUTE_GETTER(Mobility, uint8);
	}

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | ActorFactory")
	bool SetCustomMobility(const uint8& AttributeValue, bool bAddApplyDelegate = true)
	{
		IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(Mobility, uint8);
	}

	virtual void CopyWithObject(const UInterchangeFactoryBaseNode* SourceNode, UObject* Object) override;


	/** Gets the LayerNames that this Actor is supposed to be part of. */
	void GetLayerNames(TArray<FString>& OutLayerNames) const;

	/** Add LayerName that this Actor is supposed to be part of. */
	bool AddLayerName(const FString& InLayerName);

	/** Add LayerNames that this Actor is supposed to be part of. */
	bool AddLayerNames(const TArray<FString>& InLayerNames);

	/** Remove LayerName that this Actor is supposed to be part of. */
	bool RemoveLayerName(const FString& InLayerName);


	/** Gets the Tags that this Actor is supposed to have. */
	void GetTags(TArray<FString>& OutTags) const;

	/** Add Tag that this Actor is supposed to have. */
	bool AddTag(const FString& Tag);

	/** Add Tags that this Actor is supposed to have. */
	bool AddTags(const TArray<FString>& InTags);

	/** Remove Tag that this Actor is supposed to have. */
	bool RemoveTag(const FString& Tag);


	virtual void OnRestoreAllCustomAttributeDelegates() override;
private:

	bool ApplyCustomGlobalTransformToAsset(UObject* Asset) const;
	bool FillCustomGlobalTransformFromAsset(UObject* Asset);

	bool ApplyCustomComponentVisibilityToAsset(UObject* Asset) const;
	bool FillCustomComponentVisibilityFromAsset(UObject* Asset);

	bool ApplyCustomActorVisibilityToAsset(UObject* Asset) const;
	bool FillCustomActorVisibilityFromAsset(UObject* Asset);

	IMPLEMENT_NODE_ATTRIBUTE_KEY(GlobalTransform);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(LocalTransform);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ComponentVisibility);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ActorVisibility);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ActorClassName);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(Mobility);

	//A scene node can be part of multiple Layers.
	UE::Interchange::TArrayAttributeHelper<FString> LayerNames;
	UE::Interchange::TArrayAttributeHelper<FString> Tags;
};