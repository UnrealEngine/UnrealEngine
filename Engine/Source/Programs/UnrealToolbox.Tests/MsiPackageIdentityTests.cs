// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class MsiPackageIdentityTests
	{
		const string ProductCodeD = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";
		const string CanonicalProductCodeD = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
		const uint ErrorSuccess = 0;
		const uint ErrorMoreData = 234;
		const uint ErrorAccessDenied = 5;
		const uint MsiOpenPackageFlagsIgnoreMachineState = 1;

		static FileReference CreatePackageFile()
		{
			return new FileReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "sample.msi"));
		}

		[Fact]
		public void ReadsProductCodeUpgradeCodeAndProductVersionFromOnePackageHandle()
		{
			const string UpgradeCodeD = "ffffffff-eeee-4ddd-8ccc-bbbbbbbbbbbb";
			const string ProductVersion = "2026.08-preview";
			uint expectedHandle = 42;
			List<string> calls = new List<string>();
			Dictionary<string, string> properties = new Dictionary<string, string>
			{
				["ProductCode"] = ProductCodeD,
				["UpgradeCode"] = UpgradeCodeD,
				["ProductVersion"] = ProductVersion,
			};

			bool result = MsiPackageIdentity.TryReadIdentity(
				CreatePackageFile(),
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					calls.Add($"open:{flags}");
					packageHandle = expectedHandle;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) =>
				{
					Assert.Equal(expectedHandle, packageHandle);
					string propertyValue = properties[propertyName];
					calls.Add($"{propertyName}:{value.Capacity}:{valueLength}");
					if (valueLength == 0)
					{
						valueLength = (uint)propertyValue.Length;
						return ErrorMoreData;
					}
					value.Append(propertyValue);
					valueLength = (uint)propertyValue.Length;
					return ErrorSuccess;
				},
				(uint packageHandle) =>
				{
					Assert.Equal(expectedHandle, packageHandle);
					calls.Add("close");
					return ErrorSuccess;
				},
				out MsiPackageIdentityInfo? identity);

			Assert.True(result, String.Join(", ", calls));
			Assert.Equal(new MsiPackageIdentityInfo(CanonicalProductCodeD, UpgradeCodeD.ToUpperInvariant(), ProductVersion), identity);
			Assert.Equal(new[]
			{
				"open:1",
				"ProductCode:1:0",
				"ProductCode:37:37",
				"UpgradeCode:1:0",
				"UpgradeCode:37:37",
				"ProductVersion:1:0",
				"ProductVersion:16:16",
				"close",
			}, calls);
		}

		[Fact]
		public void OffWindowsNeverOpensPackage()
		{
			bool openCalled = false;

			bool result = MsiPackageIdentity.TryReadProductCode(
				CreatePackageFile(),
				() => false,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					openCalled = true;
					packageHandle = 0;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) => ErrorSuccess,
				(uint packageHandle) => ErrorSuccess,
				out string productCode);

			Assert.False(result);
			Assert.False(openCalled);
			Assert.Empty(productCode);
		}

		[Fact]
		public void ProductCodeReaderUsesIgnoreMachineStateAndReadsOnlyProductCode()
		{
			FileReference packageFile = CreatePackageFile();
			List<string> calls = new List<string>();
			uint expectedHandle = 42;
			string? openedPath = null;
			uint openedFlags = 0;

			bool result = MsiPackageIdentity.TryReadProductCode(
				packageFile,
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					calls.Add("open");
					openedPath = packagePath;
					openedFlags = flags;
					packageHandle = expectedHandle;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) =>
				{
					calls.Add($"{propertyName}:{valueLength}");
					Assert.Equal(expectedHandle, packageHandle);
					Assert.Equal("ProductCode", propertyName);
					Assert.NotNull(value);
					if (valueLength == 0)
					{
						Assert.Equal(String.Empty, value.ToString());
						Assert.Equal(1, value.Capacity);
						valueLength = (uint)ProductCodeD.Length;
						return ErrorMoreData;
					}
					Assert.Equal(ProductCodeD.Length + 1, value.Capacity);
					Assert.Equal((uint)(ProductCodeD.Length + 1), valueLength);
					Assert.Equal(0, value.Length);
					value.Append(ProductCodeD);
					valueLength = (uint)ProductCodeD.Length;
					return ErrorSuccess;
				},
				(uint packageHandle) =>
				{
					calls.Add("close");
					Assert.Equal(expectedHandle, packageHandle);
					return ErrorSuccess;
				},
				out string productCode);

			Assert.True(result, String.Join(", ", calls));
			Assert.Equal(CanonicalProductCodeD, productCode);
			Assert.Equal(packageFile.FullName, openedPath);
			Assert.Equal(MsiOpenPackageFlagsIgnoreMachineState, openedFlags);
			Assert.Equal(new[] { "open", "ProductCode:0", "ProductCode:37", "close" }, calls);
		}

		[Fact]
		public void UnreadablePropertyClosesOpenedPackageAndReturnsFalse()
		{
			bool closeCalled = false;

			bool result = MsiPackageIdentity.TryReadProductCode(
				CreatePackageFile(),
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					packageHandle = 42;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) => ErrorAccessDenied,
				(uint packageHandle) =>
				{
					closeCalled = true;
					return ErrorSuccess;
				},
				out string productCode);

			Assert.False(result);
			Assert.True(closeCalled);
			Assert.Empty(productCode);
		}

		[Fact]
		public void MoreDataWithZeroRequiredLengthClosesOpenedPackageAndReturnsFalse()
		{
			bool closeCalled = false;

			bool result = MsiPackageIdentity.TryReadProductCode(
				CreatePackageFile(),
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					packageHandle = 42;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) =>
				{
					valueLength = 0;
					return ErrorMoreData;
				},
				(uint packageHandle) =>
				{
					closeCalled = true;
					return ErrorSuccess;
				},
				out string productCode);

			Assert.False(result);
			Assert.True(closeCalled);
			Assert.Empty(productCode);
		}

		[Fact]
		public void EmptyProductCodeClosesOpenedPackageAndReturnsFalse()
		{
			bool closeCalled = false;
			int propertyCallCount = 0;

			bool result = MsiPackageIdentity.TryReadProductCode(
				CreatePackageFile(),
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					packageHandle = 42;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) =>
				{
					propertyCallCount++;
					valueLength = 1;
					return propertyCallCount == 1 ? ErrorMoreData : ErrorSuccess;
				},
				(uint packageHandle) =>
				{
					closeCalled = true;
					return ErrorSuccess;
				},
				out string productCode);

			Assert.False(result);
			Assert.True(closeCalled);
			Assert.Empty(productCode);
		}

		[Fact]
		public void MalformedProductCodeClosesOpenedPackageAndReturnsFalse()
		{
			bool closeCalled = false;
			int propertyCallCount = 0;

			bool result = MsiPackageIdentity.TryReadProductCode(
				CreatePackageFile(),
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					packageHandle = 42;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) =>
				{
					propertyCallCount++;
					if (propertyCallCount == 1)
					{
						valueLength = 8;
						return ErrorMoreData;
					}

					value.Append("malformed");
					return ErrorSuccess;
				},
				(uint packageHandle) =>
				{
					closeCalled = true;
					return ErrorSuccess;
				},
				out string productCode);

			Assert.False(result);
			Assert.True(closeCalled);
			Assert.Empty(productCode);
		}

		[Fact]
		public void FailedOpenWithNonzeroHandleDoesNotCloseAHandle()
		{
			bool closeCalled = false;

			bool result = MsiPackageIdentity.TryReadProductCode(
				CreatePackageFile(),
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					packageHandle = 42;
					return ErrorAccessDenied;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) => ErrorSuccess,
				(uint packageHandle) =>
				{
					closeCalled = true;
					return ErrorSuccess;
				},
				out string productCode);

			Assert.False(result);
			Assert.False(closeCalled);
			Assert.Empty(productCode);
		}

		[Fact]
		public void FailedSecondPropertyReadClosesOpenedPackage()
		{
			bool closeCalled = false;
			int propertyCallCount = 0;

			bool result = MsiPackageIdentity.TryReadProductCode(
				CreatePackageFile(),
				() => true,
				(string packagePath, uint flags, out uint packageHandle) =>
				{
					packageHandle = 42;
					return ErrorSuccess;
				},
				(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength) =>
				{
					propertyCallCount++;
					if (propertyCallCount == 1)
					{
						valueLength = 8;
						return ErrorMoreData;
					}

					return ErrorAccessDenied;
				},
				(uint packageHandle) =>
				{
					closeCalled = true;
					return ErrorSuccess;
				},
				out string productCode);

			Assert.False(result);
			Assert.True(closeCalled);
			Assert.Empty(productCode);
		}
	}
}
