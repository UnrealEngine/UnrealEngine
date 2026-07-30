<?xml version="1.0" encoding="utf-8"?>
<TpsData xmlns:xsd="http://www.w3.org/2001/XMLSchema" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">
  <Name>Windows SDK: XInput import library</Name>
  <Location>/Engine/Source/ThirdParty/Windows/XInput/</Location>
  <Date>2026-07-25T00:00:00.0000000-00:00</Date>
  <Function>Import library for linking against XInput1_4.dll, the Windows controller input API. Unmodified copy from Windows SDK 28000.</Function>
  <Justification>Older Windows SDKs ship an import library that exports the symbol DllMain, which ld-lld resolves incorrectly; the 28000 copy removed that export. Bundled so the fix does not depend on the SDK installed on the build machine.</Justification>
  <Eula>https://docs.microsoft.com/en-us/legal/windows-sdk/license-terms-ewdk</Eula>
  <RedistributeTo>
    <EndUserGroup>Licensees</EndUserGroup>
    <EndUserGroup>Git</EndUserGroup>
    <EndUserGroup>P4</EndUserGroup>
  </RedistributeTo>
  <LicenseFolder>None</LicenseFolder>
</TpsData>
