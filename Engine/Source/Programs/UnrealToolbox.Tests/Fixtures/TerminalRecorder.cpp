// Copyright Epic Games, Inc. All Rights Reserved.
// Test-only executable for actual Windows argv, console input, and Ctrl+C evidence.
#include <windows.h>
#include <fstream>
#include <string>
#include <vector>
#include <cstdint>

static BOOL WINAPI OnInterrupt(DWORD type)
{
	if (type == CTRL_C_EVENT)
	{
		ExitProcess(130);
	}
	return FALSE;
}

static void WriteString(std::ofstream& file, const wchar_t* value)
{
	uint32_t length = static_cast<uint32_t>(wcslen(value));
	file.write(reinterpret_cast<const char*>(&length), sizeof(length));
	file.write(reinterpret_cast<const char*>(value), length * sizeof(wchar_t));
}

int wmain(int argc, wchar_t** argv)
{
	if (argc >= 4 && std::wstring(argv[1]) == L"--control")
	{
		FreeConsole();
		if (!AttachConsole(wcstoul(argv[2], nullptr, 10)))
		{
			// Only a console that is not available yet can be retried by the readiness poll.
			return GetLastError() == ERROR_INVALID_HANDLE ? 10 : 17;
		}
		SetConsoleCtrlHandler(nullptr, TRUE);
		std::wstring action = argv[3];
		if (action == L"interrupt")
		{
			if (!GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0))
			{
				return 11;
			}
			Sleep(200);
		}
		else if (action == L"input" && argc == 5)
		{
			HANDLE input = CreateFileW(L"CONIN$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
			if (input == INVALID_HANDLE_VALUE)
			{
				return 12;
			}
			std::vector<INPUT_RECORD> records;
			for (wchar_t value : std::wstring(argv[4]))
			{
				INPUT_RECORD record = {};
				record.EventType = KEY_EVENT;
				record.Event.KeyEvent.bKeyDown = TRUE;
				record.Event.KeyEvent.wRepeatCount = 1;
				record.Event.KeyEvent.uChar.UnicodeChar = value;
				record.Event.KeyEvent.wVirtualKeyCode = value == L'\r' ? VK_RETURN : 0;
				records.push_back(record);
				record.Event.KeyEvent.bKeyDown = FALSE;
				records.push_back(record);
			}
			DWORD written = 0;
			BOOL bOk = WriteConsoleInputW(input, records.data(), static_cast<DWORD>(records.size()), &written);
			CloseHandle(input);
			if (!bOk)
			{
				return 12;
			}
		}
		else if (action == L"capture" && argc == 5)
		{
			HANDLE output = CreateFileW(L"CONOUT$", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
			if (output == INVALID_HANDLE_VALUE)
			{
				return 13;
			}
			CONSOLE_SCREEN_BUFFER_INFO info = {};
			if (!GetConsoleScreenBufferInfo(output, &info))
			{
				CloseHandle(output);
				return 13;
			}
			std::vector<wchar_t> buffer(static_cast<size_t>(info.dwSize.X) * (info.dwCursorPosition.Y + 1));
			DWORD read = 0;
			BOOL bRead = ReadConsoleOutputCharacterW(output, buffer.data(), static_cast<DWORD>(buffer.size()), {0, 0}, &read);
			CloseHandle(output);
			if (!bRead)
			{
				return 14;
			}
			std::ofstream file(argv[4], std::ios::binary);
			file.write(reinterpret_cast<const char*>(buffer.data()), read * sizeof(wchar_t));
			file.close();
			if (!file)
			{
				return 16;
			}
		}
		else
		{
			return 15;
		}
		FreeConsole();
		return 0;
	}
	if (argc < 3 || std::wstring(argv[1]) != L"--record")
	{
		return 2;
	}
	bool bInterrupt = false;
	for (int index = 3; index < argc; ++index)
	{
		bInterrupt |= std::wstring(argv[index]) == L"--interrupt";
	}
	if (bInterrupt)
	{
		SetConsoleCtrlHandler(OnInterrupt, TRUE);
	}
	// Publish a complete record so the test cannot observe a partially flushed file.
	std::wstring pendingRecord = std::wstring(argv[2]) + L".writing";
	{
		std::ofstream file(pendingRecord.c_str(), std::ios::binary);
		uint32_t count = static_cast<uint32_t>(argc - 1);
		file.write(reinterpret_cast<const char*>(&count), sizeof(count));
		for (int index = 1; index < argc; ++index)
		{
			WriteString(file, argv[index]);
		}
		std::vector<wchar_t> cwd(32768);
		GetCurrentDirectoryW(static_cast<DWORD>(cwd.size()), cwd.data());
		WriteString(file, cwd.data());
		uint64_t console = reinterpret_cast<uint64_t>(GetConsoleWindow());
		file.write(reinterpret_cast<const char*>(&console), sizeof(console));
		file.flush();
		if (!file)
		{
			return 3;
		}
	}
	if (!MoveFileExW(pendingRecord.c_str(), argv[2], MOVEFILE_WRITE_THROUGH))
	{
		return 4;
	}
	if (bInterrupt)
	{
		for (;;)
		{
			Sleep(100);
		}
	}
	return 7;
}
