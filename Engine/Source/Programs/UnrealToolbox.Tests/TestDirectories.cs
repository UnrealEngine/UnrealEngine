// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;

namespace UnrealToolbox.Tests
{
	internal static class TestDirectories
	{
		// The macOS temp folder is under the /var link, which managed tool storage rejects.
		static readonly string s_tempPath = OperatingSystem.IsMacOS()
			? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "UnrealToolbox.Tests")
			: OperatingSystem.IsWindows() ? CreatePrivateWindowsTempPath() : Path.GetTempPath();

		internal static string GetTempPath() => s_tempPath;

		internal static void SetPrivateAccess(string directory, string otherAccountEntries = "")
		{
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			DirectorySecurity security = new DirectorySecurity();
			security.SetSecurityDescriptorSddlForm($"D:P(A;OICI;FA;;;{identity.User!.Value})(A;OICI;FA;;;SY)(A;OICI;FA;;;BA){otherAccountEntries}", AccessControlSections.Access);
			new DirectoryInfo(directory).SetAccessControl(security);
		}

		// Other accounts can change files in the Windows temp folder on some machines, and managed tool storage refuses such a root.
		// A short account hash separates shared-temp users without exhausting native command and shortcut path limits.
		static string CreatePrivateWindowsTempPath()
		{
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			string accountHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity.User!.Value)))[..16];
			string path = Path.Combine(Path.GetTempPath(), $"UTT-{accountHash}");
			Directory.CreateDirectory(path);
			SetPrivateAccess(path);
			return path;
		}
	}
}
