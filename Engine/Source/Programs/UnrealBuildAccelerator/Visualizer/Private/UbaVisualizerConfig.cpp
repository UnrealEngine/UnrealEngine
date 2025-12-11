// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaVisualizerConfig.h"
#include "UbaConfig.h"
#include "UbaPlatform.h"

namespace uba
{
	VisualizerConfig::VisualizerConfig(const tchar* fn) : filename(fn)
	{
		fontName = TC("Arial");
	}

	bool VisualizerConfig::Load(Logger& logger)
	{
		Config config;
		if (!config.LoadFromFile(logger, filename.c_str()))
		{
			#if PLATFORM_WINDOWS
			DWORD value = 1;
			DWORD valueSize = sizeof(value);
			if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &value, &valueSize) == ERROR_SUCCESS)
				DarkMode = value == 0;
			#endif
			return false;
		}
		config.GetValueAsInt(x, L"X");
		config.GetValueAsInt(y, L"Y");
		config.GetValueAsU32(width, L"Width");
		config.GetValueAsU32(height, L"Height");
		config.GetValueAsU32(fontSize, L"FontSize");
		config.GetValueAsString(fontName, L"FontName");
		config.GetValueAsU32(maxActiveVisible, L"MaxActiveVisible");
		config.GetValueAsU32(maxActiveProcessHeight, L"MaxActiveProcessHeight");

		config.GetValueAsU32(boxHeight, L"BoxHeight");
		u64 temp;
		if (config.GetValueAsU64(temp, L"HorizontalScrollValue"))
			horizontalScaleValue = float(double(temp) / 10000000.0);

#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) config.GetValueAsBool(show##name, L"Show" #name);
		UBA_VISUALIZER_FLAGS1
		#undef UBA_VISUALIZER_FLAG
		#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) config.GetValueAsBool(name, TC(#name));
		UBA_VISUALIZER_FLAGS2
		#undef UBA_VISUALIZER_FLAG

		fontSize = Min(fontSize, 30u);
		return true;
	}

	bool VisualizerConfig::Save(Logger& logger)
	{
		Config config;
		config.AddValue(L"X", x);
		config.AddValue(L"Y", y);
		config.AddValue(L"Width", width);
		config.AddValue(L"Height", height);
		config.AddValue(L"FontSize", fontSize);
		config.AddValue(L"FontName", fontName.c_str());
		config.AddValue(L"MaxActiveVisible", maxActiveVisible);
		config.AddValue(L"MaxActiveProcessHeight", maxActiveProcessHeight);

		config.AddValue(L"BoxHeight", boxHeight);
		config.AddValue(L"HorizontalScrollValue", u64(double(horizontalScaleValue)*10000000.0));

		#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) config.AddValue(L"Show" #name, show##name);
		UBA_VISUALIZER_FLAGS1
		#undef UBA_VISUALIZER_FLAG
		#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) config.AddValue(TC(#name), name);
		UBA_VISUALIZER_FLAGS2
		#undef UBA_VISUALIZER_FLAG
		return config.SaveToFile(logger, filename.c_str());
	}
}