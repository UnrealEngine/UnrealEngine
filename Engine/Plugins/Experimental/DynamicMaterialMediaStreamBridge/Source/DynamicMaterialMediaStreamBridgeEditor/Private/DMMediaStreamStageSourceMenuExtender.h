// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UDMMenuContext;
class UToolMenu;

class FDMMEdiaStreamStageSourceMenuExtender
{
public:
	static FDMMEdiaStreamStageSourceMenuExtender& Get();

	void Integrate();

private:
	bool bIntegrated = false;

	void ExtendMenu(UToolMenu* InMenu);

	void ChangeSourceToMediaStreamFromContext(UDMMenuContext* InMenuContext);
};
