#!/bin/bash
set -euo pipefail

ScriptDir="$(cd "$(dirname "$0")" && pwd)"
P4VPath="SubmitTool"
if [ -e "$ScriptDir/P4VId.txt" ]; then
    P4VPath=$(cat "$ScriptDir/P4VId.txt")
fi

SubmitToolApp="$ScriptDir/Mac/SubmitTool.app"
Action="${1:-install}"
if [[ $# -gt 1 || ( "$Action" != "install" && "$Action" != "--uninstall" ) ]]; then
    echo "Usage: $0 [install|--uninstall]" >&2
    exit 1
fi
P4Xml="$HOME/Library/Preferences/com.perforce.p4v/customtools.xml"

if [[ "$Action" != "--uninstall" && ! -f "$SubmitToolApp/Contents/MacOS/SubmitTool" ]]; then
    echo "SubmitTool executable does not exist: $SubmitToolApp/Contents/MacOS/SubmitTool" >&2
    exit 1
fi

if [[ "$Action" != "--uninstall" || -s "$P4Xml" ]]; then
    echo "Updating $P4Xml..."
    mkdir -p "$(dirname "$P4Xml")"
    Temporary=$(mktemp "$P4Xml.XXXXXX")
    trap 'rm -f "$Temporary" "$Temporary.input"' EXIT
    Source="$P4Xml"
    if [[ ! -s "$Source" ]]; then
        Source="$Temporary.input"
        printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' '<!--perforce-xml-version=1.0-->' '<CustomToolDefList varName="customtooldeflist"/>' > "$Source"
    fi

    # xsltproc ships with macOS. Copy existing nodes and replace only this menu entry.
    xsltproc --nonet --stringparam menu "$P4VPath" --stringparam app "$SubmitToolApp" --stringparam action "$Action" - "$Source" > "$Temporary" <<'XSLT'
<?xml version="1.0"?>
<xsl:stylesheet version="1.0" xmlns:xsl="http://www.w3.org/1999/XSL/Transform">
  <xsl:output method="xml" encoding="UTF-8" indent="yes"/>
  <xsl:param name="menu"/>
  <xsl:param name="app"/>
  <xsl:param name="action"/>
  <xsl:template match="/">
    <xsl:if test="not(CustomToolDefList)">
      <xsl:message terminate="yes">Unsupported P4V custom tools XML</xsl:message>
    </xsl:if>
    <xsl:apply-templates/>
  </xsl:template>
  <xsl:template match="@*|node()">
    <xsl:copy><xsl:apply-templates select="@*|node()"/></xsl:copy>
  </xsl:template>
  <xsl:template match="CustomToolDefList/CustomToolDef">
    <xsl:if test="not(Definition/Name = $menu)">
      <xsl:copy><xsl:apply-templates select="@*|node()"/></xsl:copy>
    </xsl:if>
  </xsl:template>
  <xsl:template match="/CustomToolDefList">
    <xsl:copy>
      <xsl:apply-templates select="@*|node()"/>
      <xsl:if test="$action != '--uninstall'">
        <CustomToolDef>
          <Definition>
            <Name><xsl:value-of select="$menu"/></Name>
            <Command><xsl:value-of select="$app"/></Command>
            <Arguments>-n --args -server $p -user $u -client $c -root-dir \"$r\" -cl %p</Arguments>
          </Definition>
          <AddToContext>true</AddToContext>
        </CustomToolDef>
      </xsl:if>
    </xsl:copy>
  </xsl:template>
</xsl:stylesheet>
XSLT
    mv -f "$Temporary" "$P4Xml"
fi

