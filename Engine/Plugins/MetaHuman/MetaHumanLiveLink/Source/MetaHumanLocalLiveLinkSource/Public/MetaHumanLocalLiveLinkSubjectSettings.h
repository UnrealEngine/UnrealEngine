// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLiveLinkSubjectSettings.h"
#include "MetaHumanMediaSourceCreateParams.h"

#include "Pipeline/PipelineData.h"

#include "MetaHumanLocalLiveLinkSubjectSettings.generated.h"



UCLASS()
class METAHUMANLOCALLIVELINKSOURCE_API UMetaHumanLocalLiveLinkSubjectSettings : public UMetaHumanLiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	virtual void Setup();
	virtual void SetSubject(class FMetaHumanLocalLiveLinkSubject* InSubject);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnUpdate, TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData);
	FOnUpdate UpdateDelegate;

	class FMetaHumanLocalLiveLinkSubject* Subject = nullptr;

	UPROPERTY(Transient)
	bool bHasSubject = false;
};