// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Test-only executable for actual Windows argv, console input, and Ctrl+C evidence.
#include <windows.h>
#include <tlhelp32.h>
#include <sddl.h>
#pragma comment(lib, "advapi32.lib")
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

static bool WriteConsoleText(const wchar_t* text)
{
	HANDLE input = CreateFileW(L"CONIN$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (input == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	std::vector<INPUT_RECORD> records;
	for (wchar_t value : std::wstring(text))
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
	return bOk != FALSE;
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
		if (action == L"interrupt" || action == L"interrupt-hold" || action == L"hold")
		{
			if (action != L"hold" && !GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0))
			{
				return 11;
			}
			if (action == L"hold")
			{
				if (argc != 5) { return 15; }
				std::ofstream ready((std::wstring(argv[4]) + L".ready").c_str());
				ready << "ready";
				ready.close();
				if (!ready) { return 22; }
			}
			if ((action == L"interrupt-hold" || action == L"hold") && argc == 5)
			{
				ULONGLONG started = GetTickCount64();
				while (GetFileAttributesW(argv[4]) == INVALID_FILE_ATTRIBUTES && GetTickCount64() - started < 60000)
				{
					Sleep(10);
				}
				if (GetFileAttributesW(argv[4]) == INVALID_FILE_ATTRIBUTES)
				{
					return 22;
				}
			}
			else
			{
				Sleep(200);
			}
		}
		else if (action == L"drain" && argc == 6)
		{
			HANDLE input = CreateFileW(L"CONIN$", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
			DWORD count = 0;
			DWORD read = 0;
			BOOL bOk = input != INVALID_HANDLE_VALUE && GetNumberOfConsoleInputEvents(input, &count) && count > 0;
			if (std::wstring(argv[4]) == L"partial") { count /= 2; }
			std::vector<INPUT_RECORD> records(count);
			bOk = bOk && ReadConsoleInputW(input, records.data(), count, &read) && read == count;
			CloseHandle(input);
			if (!bOk) { return 21; }
			if (wcslen(argv[5]) > 0 && !WriteConsoleText(argv[5])) { return 12; }
		}
		else if (action == L"input" && argc == 5)
		{
			if (!WriteConsoleText(argv[4]))
			{
				return 12;
			}
		}
		else if (action == L"prompt-mode" || action == L"raw-input-mode")
		{
			HANDLE input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
			DWORD mode = 0;
			BOOL bOk = input != INVALID_HANDLE_VALUE && GetConsoleMode(input, &mode);
			bOk = bOk && (action == L"raw-input-mode"
				? SetConsoleMode(input, (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) & ~(ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT))
				: (mode & ENABLE_VIRTUAL_TERMINAL_INPUT) == 0);
			CloseHandle(input);
			if (!bOk)
			{
				return 18;
			}
		}
		else if (action == L"set-code-pages" && argc == 5)
		{
			UINT page = wcstoul(argv[4], nullptr, 10);
			if (!SetConsoleCP(page) || !SetConsoleOutputCP(page))
			{
				return 19;
			}
		}
		else if (action == L"code-pages" && argc == 5)
		{
			UINT page = wcstoul(argv[4], nullptr, 10);
			if (GetConsoleCP() != page || GetConsoleOutputCP() != page)
			{
				return 20;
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
			SHORT lastRow = info.dwCursorPosition.Y > info.srWindow.Bottom ? info.dwCursorPosition.Y : info.srWindow.Bottom;
			std::vector<wchar_t> buffer(static_cast<size_t>(info.dwSize.X) * (lastRow + 1));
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
	// A copied Node fixture carries an entrypoint argument without executing JavaScript.
	std::wstring executable = argv[0];
	std::wstring executableName = executable.substr(executable.find_last_of(L"/\\") + 1);
	std::wstring entrypoint;
	if (argc > 1 && _wcsicmp(executableName.c_str(), L"node.exe") == 0)
	{
		entrypoint = argv[1];
		--argc;
		++argv;
	}
	if (argc < 3 || std::wstring(argv[1]) != L"--record")
	{
		return 2;
	}
	bool bInterrupt = false;
	bool bCooperativeClose = false;
	bool bDirtyTerminal = false;
	bool bAlternateScreen = false;
	bool bStartupDialog = false;
	bool bHooksReview = false;
	bool bEofOnly = false;
	bool bDenyModuleRead = false;
	bool bProcessedClose = false;
	bool bSlowClose = false;
	bool bConsumeConsoleInput = false;
	bool bQueueConsoleInput = false;
	bool bChildQueuesInput = false;
	bool bChildSpawnsConsoleChild = false;
	bool bPipelineInput = false;
	const wchar_t* childRecord = nullptr;
	const wchar_t* releaseFile = nullptr;
	for (int index = 3; index < argc; ++index)
	{
		bInterrupt |= std::wstring(argv[index]) == L"--interrupt";
		bCooperativeClose |= std::wstring(argv[index]) == L"--cooperative-close";
		bDirtyTerminal |= std::wstring(argv[index]) == L"--dirty-terminal";
		bAlternateScreen |= std::wstring(argv[index]) == L"--alternate-screen";
		bStartupDialog |= std::wstring(argv[index]) == L"--startup-dialog";
		bHooksReview |= std::wstring(argv[index]) == L"--hooks-review";
		bEofOnly |= std::wstring(argv[index]) == L"--eof-only";
		bDenyModuleRead |= std::wstring(argv[index]) == L"--deny-module-read";
		bProcessedClose |= std::wstring(argv[index]) == L"--processed-close";
		bSlowClose |= std::wstring(argv[index]) == L"--slow-close";
		bConsumeConsoleInput |= std::wstring(argv[index]) == L"--consume-console-input";
		bQueueConsoleInput |= std::wstring(argv[index]) == L"--queue-console-input";
		bChildQueuesInput |= std::wstring(argv[index]) == L"--child-queues-input";
		bChildSpawnsConsoleChild |= std::wstring(argv[index]) == L"--child-spawns-console-child";
		bPipelineInput |= std::wstring(argv[index]) == L"--pipeline-input";
		if (std::wstring(argv[index]) == L"--release" && index + 1 < argc)
		{
			releaseFile = argv[++index];
		}
		if (std::wstring(argv[index]) == L"--spawn-console-child" && index + 1 < argc)
		{
			childRecord = argv[++index];
		}
	}
	if (bPipelineInput && GetFileType(GetStdHandle(STD_INPUT_HANDLE)) != FILE_TYPE_PIPE)
	{
		return 5;
	}
	if (bDenyModuleRead)
	{
		// Deny module enumeration while retaining image queries and cleanup for this disposable process.
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(D;;0x10;;;WD)(A;;GA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr))
		{
			return 8;
		}
		BOOL bOk = SetKernelObjectSecurity(GetCurrentProcess(), DACL_SECURITY_INFORMATION, descriptor);
		LocalFree(descriptor);
		if (!bOk)
		{
			return 8;
		}
	}
	if (bInterrupt)
	{
		SetConsoleCtrlHandler(OnInterrupt, TRUE);
	}
	if (bCooperativeClose)
	{
		DWORD mode = 0;
		HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
		DWORD cleared = ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | (bProcessedClose ? 0 : ENABLE_PROCESSED_INPUT);
		if (!GetConsoleMode(input, &mode) || !SetConsoleMode(input, mode & ~cleared))
		{
			return 5;
		}
	}
	if (bDirtyTerminal)
	{
		DWORD inputMode = 0;
		DWORD outputMode = 0;
		if (!GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &inputMode) || !GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &outputMode)
			|| !SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), (inputMode | ENABLE_VIRTUAL_TERMINAL_INPUT) & ~(ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT))
			|| !SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), outputMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING))
		{
			return 5;
		}
		DWORD written = 0;
		std::wstring reporting;
		if (bAlternateScreen)
		{
			reporting = L"\x1b[5;1Hterminal-original-screen-marker\x1b[?1049h";
		}
		reporting += L"\x1b[?1003h\x1b[?1004h\x1b[?1006h\x1b[?2004h";
		reporting += L"\x1b[Hterminal-stale-screen-top\x1b[10;1Hterminal-stale-screen-bottom\x1b[2;1H\x1b[?25l";
		if (!WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), reporting.c_str(), static_cast<DWORD>(reporting.size()), &written, nullptr))
		{
			return 5;
		}
		std::vector<INPUT_RECORD> records;
		for (wchar_t value : std::wstring(L"terminal-events-pending"))
		{
			INPUT_RECORD record = {};
			record.EventType = KEY_EVENT;
			record.Event.KeyEvent.bKeyDown = TRUE;
			record.Event.KeyEvent.wRepeatCount = 1;
			record.Event.KeyEvent.uChar.UnicodeChar = value;
			records.push_back(record);
		}
		if (!WriteConsoleInputW(GetStdHandle(STD_INPUT_HANDLE), records.data(), static_cast<DWORD>(records.size()), &written) || written != records.size())
		{
			return 5;
		}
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
		uint32_t processId = GetCurrentProcessId();
		file.write(reinterpret_cast<const char*>(&processId), sizeof(processId));
		HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (snapshot == INVALID_HANDLE_VALUE) { return 3; }
		PROCESSENTRY32W entry = {};
		entry.dwSize = sizeof(entry);
		uint32_t parentId = 0;
		if (Process32FirstW(snapshot, &entry))
		{
			do
			{
				if (entry.th32ProcessID == processId) { parentId = entry.th32ParentProcessID; break; }
			} while (Process32NextW(snapshot, &entry));
		}
		CloseHandle(snapshot);
		file.write(reinterpret_cast<const char*>(&parentId), sizeof(parentId));
		FILETIME creation = {}, exit = {}, kernel = {}, user = {};
		HANDLE parent = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parentId);
		if (parent != nullptr)
		{
			BOOL bRead = GetProcessTimes(parent, &creation, &exit, &kernel, &user);
			CloseHandle(parent);
			if (!bRead) { return 3; }
		}
		uint64_t parentStarted = (static_cast<uint64_t>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
		file.write(reinterpret_cast<const char*>(&parentStarted), sizeof(parentStarted));
		std::vector<wchar_t> environment(32768);
		for (const wchar_t* name : { L"CODEX_MANAGED_BY_NPM", L"CODEX_MANAGED_BY_BUN", L"CODEX_MANAGED_BY_PNPM", L"CODEX_MANAGED_BY_VITE_PLUS", L"CODEX_MANAGED_PACKAGE_ROOT" })
		{
			environment[0] = L'\0';
			GetEnvironmentVariableW(name, environment.data(), static_cast<DWORD>(environment.size()));
			WriteString(file, environment.data());
		}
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
	if (childRecord != nullptr)
	{
		std::wstring command = L"\"" + executable + L"\"";
		if (!entrypoint.empty())
		{
			command += L" \"" + entrypoint + L"\"";
		}
		command += L" --record \"" + std::wstring(childRecord) + L"\" --dirty-terminal";
		if (bChildSpawnsConsoleChild)
		{
			command += L" --spawn-console-child \"" + std::wstring(childRecord) + L".grandchild\" --child-queues-input";
		}
		else
		{
			command += bChildQueuesInput ? L" --queue-console-input" : L" --consume-console-input";
			command += L" --release \"" + std::wstring(childRecord) + L".release\"";
		}
		STARTUPINFOW startup = {};
		startup.cb = sizeof(startup);
		PROCESS_INFORMATION child = {};
		if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &child))
		{
			return 9;
		}
		CloseHandle(child.hThread);
		ULONGLONG started = GetTickCount64();
		while (GetFileAttributesW(childRecord) == INVALID_FILE_ATTRIBUTES && GetTickCount64() - started < 5000 && WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT)
		{
			Sleep(10);
		}
		BOOL bReady = GetFileAttributesW(childRecord) != INVALID_FILE_ATTRIBUTES;
		if (!bReady && WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT)
		{
			TerminateProcess(child.hProcess, 9);
			WaitForSingleObject(child.hProcess, 5000);
		}
		if (bReady && releaseFile != nullptr)
		{
			while (GetFileAttributesW(releaseFile) == INVALID_FILE_ATTRIBUTES && WaitForSingleObject(child.hProcess, 25) == WAIT_TIMEOUT)
			{
			}
		}
		CloseHandle(child.hProcess);
		return bReady ? 7 : 9;
	}
	if (bQueueConsoleInput || bConsumeConsoleInput || bPipelineInput)
	{
		if (releaseFile == nullptr) { return 22; }
		ULONGLONG started = GetTickCount64();
		while (GetFileAttributesW(releaseFile) == INVALID_FILE_ATTRIBUTES && GetTickCount64() - started < 60000)
		{
			Sleep(10);
		}
		if (GetFileAttributesW(releaseFile) == INVALID_FILE_ATTRIBUTES) { return 22; }
		if (bQueueConsoleInput)
		{
			return WriteConsoleText(L"terminal-child-events-pending") ? 7 : 6;
		}
	}
	if (bConsumeConsoleInput)
	{
		Sleep(250);
		DWORD count = 0;
		DWORD read = 0;
		HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
		if (!GetNumberOfConsoleInputEvents(input, &count))
		{
			return 6;
		}
		std::vector<INPUT_RECORD> records(count);
		if (count > 0 && (!ReadConsoleInputW(input, records.data(), count, &read) || read != count))
		{
			return 6;
		}
		Sleep(1400);
		return 0;
	}
	if (bPipelineInput)
	{
		std::ofstream received((std::wstring(argv[2]) + L".stdin").c_str(), std::ios::binary);
		char buffer[256];
		DWORD read = 0;
		BOOL bRead;
		do
		{
			bRead = ReadFile(GetStdHandle(STD_INPUT_HANDLE), buffer, sizeof(buffer), &read, nullptr);
			if (bRead && read > 0) { received.write(buffer, read); }
		}
		while (bRead && read > 0);
		DWORD error = GetLastError();
		received.close();
		return received && (bRead || error == ERROR_BROKEN_PIPE) ? 0 : 6;
	}
	if (bCooperativeClose)
	{
		bStartupDialog |= bHooksReview;
		unsigned int presses = 0;
		for (;;)
		{
			INPUT_RECORD record = {};
			DWORD read = 0;
			if (!ReadConsoleInputW(GetStdHandle(STD_INPUT_HANDLE), &record, 1, &read))
			{
				return 6;
			}
			if (bHooksReview && record.EventType == KEY_EVENT && record.Event.KeyEvent.bKeyDown
				&& record.Event.KeyEvent.wVirtualKeyCode == VK_ESCAPE && record.Event.KeyEvent.uChar.UnicodeChar == 27
				&& record.Event.KeyEvent.dwControlKeyState == 0)
			{
				bStartupDialog = false;
				presses = 0;
			}
			if (record.EventType == KEY_EVENT && record.Event.KeyEvent.bKeyDown
				&& (record.Event.KeyEvent.dwControlKeyState & LEFT_CTRL_PRESSED) != 0)
			{
				wchar_t key = record.Event.KeyEvent.uChar.UnicodeChar;
				if ((key == 4 && ++presses == 2 && !bStartupDialog) || (key == 3 && !bEofOnly && (!bStartupDialog || presses >= 2)))
				{
					if (bSlowClose && key == 4)
					{
						Sleep(750);
					}
					return 0;
				}
			}
		}
	}
	if (bInterrupt)
	{
		for (;;)
		{
			Sleep(100);
		}
	}
	return bDirtyTerminal ? 1 : 7;
}
