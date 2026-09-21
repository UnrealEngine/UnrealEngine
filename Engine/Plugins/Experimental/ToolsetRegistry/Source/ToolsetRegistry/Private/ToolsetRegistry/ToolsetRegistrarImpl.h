// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetCore/ToolsetRegistrar.h"

namespace UE::ToolsetRegistry
{
	// Bridges the IToolsetRegistrar modular feature to this plugin's registry. Forwards to
	// UToolsetRegistry rather than reimplementing its checks, so the two cannot drift.
	class FToolsetRegistrarImpl final : public UE::Toolset::IToolsetRegistrar
	{
	public:
		virtual bool RegisterToolsetClass(UClass* ProviderClass) override;
		virtual void UnregisterToolsetClass(UClass* ProviderClass) override;
	};
}
