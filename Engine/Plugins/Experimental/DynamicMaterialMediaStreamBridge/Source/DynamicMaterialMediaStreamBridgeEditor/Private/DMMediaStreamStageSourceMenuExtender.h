// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UDMMenuContext;
class UToolMenu;
struct FToolMenuSection;

class FDMMediaStreamStageSourceMenuExtender
{
public:
	static FDMMediaStreamStageSourceMenuExtender& Get();

	void Integrate();

private:
	bool bIntegrated = false;

	void ExtendMenu_ChangeSource(UToolMenu* InMenu);

	void ExtendMenu_AddLayer(UToolMenu* InMenu);

	void ChangeSourceToMediaStreamFromContext(UDMMenuContext* InMenuContext);

	void AddMediaStreamLayerFromContext(UDMMenuContext* InMenuContext);
};
