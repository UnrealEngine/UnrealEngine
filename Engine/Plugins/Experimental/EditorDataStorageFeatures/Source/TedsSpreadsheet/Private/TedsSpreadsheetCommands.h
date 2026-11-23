// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Framework/Commands/Commands.h"

namespace UE::Editor::DataStorage
{
	class FTedsSpreadsheetCommands : public TCommands<FTedsSpreadsheetCommands>
	{
	public:
		FTedsSpreadsheetCommands();

		virtual void RegisterCommands() override;

		TSharedPtr<FUICommandInfo> Save;
	};
}
