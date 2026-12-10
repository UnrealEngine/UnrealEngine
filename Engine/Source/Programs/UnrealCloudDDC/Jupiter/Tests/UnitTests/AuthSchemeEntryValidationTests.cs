// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel.DataAnnotations;
using System.Linq;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.UnitTests
{
	[TestClass]
	public class AuthSchemeEntryValidationTests
	{
		static string[] Errors(AuthSchemeEntry scheme)
		{
			return scheme.Validate(new ValidationContext(scheme)).Select(r => r.ErrorMessage ?? "").ToArray();
		}

		[TestMethod]
		public void AJwtBearerSchemeValidates()
		{
			Assert.AreEqual(0, Errors(new AuthSchemeEntry { Implementation = SchemeImplementations.JWTBearer, JwtAuthority = "https://issuer.test", JwtAudience = "aud" }).Length);
			Assert.AreEqual(0, Errors(new AuthSchemeEntry { Implementation = SchemeImplementations.JWTBearer, JwtAuthority = "https://issuer.test", JwtAudience = "aud", JwtIssuers = new[] { "ISSUER_TEST" }, ResourcePermissions = true }).Length);
		}

		[TestMethod]
		public void AJwtBearerSchemeWithoutAuthorityOrAudienceIsRefused()
		{
			Assert.AreEqual(2, Errors(new AuthSchemeEntry { Implementation = SchemeImplementations.JWTBearer }).Length);
		}

		[TestMethod]
		public void AnOktaSchemeValidatesAndRefusesTheJwtBearerOnlySettings()
		{
			AuthSchemeEntry okta = new AuthSchemeEntry { Implementation = SchemeImplementations.Okta, OktaDomain = "https://okta.test", JwtAuthority = "https://okta.test/oauth2/abc", JwtAudience = "aud" };
			Assert.AreEqual(0, Errors(okta).Length);
			okta.JwtIssuers = new[] { "ISSUER_TEST" };
			Assert.AreEqual(1, Errors(okta).Length);
			okta.JwtIssuers = System.Array.Empty<string>();
			okta.ResourcePermissions = true;
			Assert.AreEqual(1, Errors(okta).Length);
		}
	}
}
