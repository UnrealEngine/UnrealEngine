// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#define CHECK_TRUE(x) \
	if (!(x)) \
		return logger.Error(TC("Failed %s (%s:%u)"), TC(#x), __FILE__, __LINE__);

