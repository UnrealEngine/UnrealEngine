// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraTypes.h"
#include "Widgets/SCompoundWidget.h"

DECLARE_DELEGATE_OneParam(FOnNiagaraDiffVersionPicked, const FGuid& /*VersionGuid*/);

/** Picks which version of a script or emitter one side of a diff window shows. */
class SNiagaraDiffVersionPicker : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraDiffVersionPicker) {}
		SLATE_ARGUMENT(TArray<FNiagaraAssetVersion>, Versions)
		SLATE_ARGUMENT(FGuid, ExposedVersion)
		/** A version that isn't in Versions, or an invalid guid, picks the exposed version. */
		SLATE_ARGUMENT(FGuid, InitialVersion)
		SLATE_EVENT(FOnNiagaraDiffVersionPicked, OnVersionPicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	FGuid GetVersion() const;

private:
	using FVersionItem = TSharedPtr<FNiagaraAssetVersion>;

	FText GetVersionText(const FNiagaraAssetVersion& Version) const;
	FText GetSelectedVersionText() const;
	TSharedRef<SWidget> MakeVersionWidget(FVersionItem Item) const;
	void OnVersionSelected(FVersionItem Item, ESelectInfo::Type SelectInfo);

	TArray<FVersionItem> Versions;
	FVersionItem SelectedVersion;
	FGuid ExposedVersion;
	FOnNiagaraDiffVersionPicked OnVersionPicked;
};
