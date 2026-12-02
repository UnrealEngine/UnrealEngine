// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::Fuel::PythonSupport
{
	/**
	 * Binds Python's resolvers for unreal.<Name> misses and extension method misses, so a miss starts the module that
	 * would supply the name, and unbinds them at shutdown. Call once boot can start modules on demand.
	 */
	void BindResolvers();
}
