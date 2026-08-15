// Copyright Epic Games, Inc. All Rights Reserved.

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
		const string ProductCodeD = "11111111-2222-4333-8444-555555555555";
		const string CanonicalProductCodeD = "11111111-2222-4333-8444-555555555555";
		const uint ErrorSuccess = 0;
		const uint ErrorMoreData = 234;
		const uint ErrorAccessDenied = 5;
		const uint MsiOpenPackageFlagsIgnoreMachineState = 1;

		static FileReference CreatePackageFile()
		{
			return new FileReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "sample.msi"));
		}

		[Fact]
		public void OffWindowsDoesNotOpenPackage()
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
		public void ReadsCanonicalProductCodeWithExactNativeCallSequence()
		{
			FileReference packageFile = CreatePackageFile();
			List<string> calls = new List<string>();
			uint expectedHandle = 42;
			int propertyCallCount = 0;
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
					calls.Add("get");
					Assert.Equal(expectedHandle, packageHandle);
					Assert.Equal("ProductCode", propertyName);
					Assert.NotNull(value);
					propertyCallCount++;

					if (propertyCallCount == 1)
					{
						Assert.Equal(String.Empty, value.ToString());
						Assert.Equal(1, value.Capacity);
						Assert.Equal(0U, valueLength);
						valueLength = (uint)CanonicalProductCodeD.Length;
						return ErrorMoreData;
					}

					Assert.Equal(CanonicalProductCodeD.Length + 1, value.Capacity);
					Assert.Equal((uint)(CanonicalProductCodeD.Length + 1), valueLength);
					Assert.Equal(0, value.Length);
					value.Append(CanonicalProductCodeD);
					valueLength = (uint)CanonicalProductCodeD.Length;
					return ErrorSuccess;
				},
				(uint packageHandle) =>
				{
					calls.Add("close");
					Assert.Equal(expectedHandle, packageHandle);
					return ErrorSuccess;
				},
				out string productCode);

			Assert.True(result);
			Assert.Equal(CanonicalProductCodeD, productCode);
			Assert.Equal(packageFile.FullName, openedPath);
			Assert.Equal(MsiOpenPackageFlagsIgnoreMachineState, openedFlags);
			Assert.Equal(new[] { "open", "get", "get", "close" }, calls);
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
