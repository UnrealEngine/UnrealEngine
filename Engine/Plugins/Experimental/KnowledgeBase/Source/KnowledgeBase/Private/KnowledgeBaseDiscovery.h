// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::KnowledgeBase::Discovery
{
	/**
	 * Registers a markdown base for every marker file under the known roots, plus every config-declared
	 * root. Only marker files are read; the directory walk happens on first query.
	 */
	void RegisterDiscoveredBases();
}
