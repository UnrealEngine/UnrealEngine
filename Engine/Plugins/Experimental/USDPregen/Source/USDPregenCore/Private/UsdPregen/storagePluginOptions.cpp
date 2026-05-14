// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/storagePluginOptions.h"

#include <sstream>

PREGEN_NAMESPACE_OPEN_SCOPE

bool
StoragePluginOptions::operator==(const StoragePluginOptions& rhs) const
{
	return
		pluginName == rhs.pluginName &&
		manifestDir == rhs.manifestDir &&
		packageSubPathTemplate == rhs.packageSubPathTemplate;
}

bool
StoragePluginOptions::operator!=(const StoragePluginOptions& rhs) const
{
	return !(*this == rhs);
}

std::string
StoragePluginOptions::DumpToString() const
{
	std::ostringstream os;

	os << "StoragePluginOptions {\n";

	os << "  pluginName: \""
	   << pluginName << "\"\n";

	os << "  manifestDir: \""
	   << manifestDir << "\"\n";

	os << "  packageSubPathTemplate: \""
	   << packageSubPathTemplate << "\"\n";

	os << "}";

	return os.str();
}

PREGEN_NAMESPACE_CLOSE_SCOPE

#endif // USE_USD_SDK
