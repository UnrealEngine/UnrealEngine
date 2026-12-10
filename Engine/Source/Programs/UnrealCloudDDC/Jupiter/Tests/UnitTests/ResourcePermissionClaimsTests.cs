// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using System.Security.Claims;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.UnitTests
{
	[TestClass]
	public class ResourcePermissionClaimsTests
	{
		static string[] Permissions(params Claim[] claims)
		{
			ClaimsIdentity identity = new(claims, "test");
			ResourcePermissionClaims.AddTo(identity);
			return identity.FindAll(ResourcePermissionClaims.ResourcePermissionClaim).Select(c => c.Value).OrderBy(v => v).ToArray();
		}

		[TestMethod]
		public void EachResourceObjectClaimGivesOneClaimPerPermission()
		{
			CollectionAssert.AreEqual(
				new[] { "a#reader", "a#writer", "b#reader" },
				Permissions(
					new Claim("resources", "{\"resource_id\":\"a\",\"permission\":[\"writer\",\"reader\"]}", "JSON"),
					new Claim("resources", "{\"resource_id\":\"b\",\"permission\":[\"reader\"]}", "JSON")));
		}

		[TestMethod]
		public void AWholeListInOneClaimIsReadToo()
		{
			CollectionAssert.AreEqual(
				new[] { "a#reader", "b#reader" },
				Permissions(new Claim("resources", "[{\"resource_id\":\"a\",\"permission\":[\"reader\"]},{\"resource_id\":\"b\",\"permission\":[\"reader\",\"reader\"]}]", "JSON_ARRAY")));
		}

		[TestMethod]
		public void MalformedEntriesAreIgnored()
		{
			CollectionAssert.AreEqual(
				new[] { "ok#reader" },
				Permissions(
					new Claim("resources", "not json"),
					new Claim("resources", "{\"resource_id\":\"\",\"permission\":[\"reader\"]}"),
					new Claim("resources", "{\"resource_id\":\"x\",\"permission\":\"reader\"}"),
					new Claim("resources", "{\"resource_id\":\"y\",\"permission\":[1,\"\"]}"),
					new Claim("resources", "{\"resource_id\":\"ok\",\"permission\":[\"reader\"]}")));
		}

		[TestMethod]
		public void ATokensOwnResourcePermissionClaimsAreDropped()
		{
			CollectionAssert.AreEqual(
				new[] { "a#reader" },
				Permissions(
					new Claim(ResourcePermissionClaims.ResourcePermissionClaim, "a#writer"),
					new Claim("resources", "{\"resource_id\":\"a\",\"permission\":[\"reader\"]}")));
			Assert.AreEqual(0, Permissions(new Claim(ResourcePermissionClaims.ResourcePermissionClaim, "a#writer")).Length);
		}

		[TestMethod]
		public void APaddedOrDifferentlyCasedResourcePermissionClaimIsDroppedToo()
		{
			// policies match claim types trimmed and ignoring case, so these would grant access if they survived
			ClaimsIdentity identity = new(new[] { new Claim(" resource-permission ", "a#writer"), new Claim("Resource-Permission", "b#writer") }, "test");
			ResourcePermissionClaims.AddTo(identity);
			Assert.IsFalse(identity.Claims.Any(c => string.Equals(c.Type.Trim(), ResourcePermissionClaims.ResourcePermissionClaim, System.StringComparison.OrdinalIgnoreCase)));
		}
	}
}
