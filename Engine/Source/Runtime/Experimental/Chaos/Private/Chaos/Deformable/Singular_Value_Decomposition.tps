<?xml version="1.0" encoding="utf-8"?>
<TpsData xmlns:xsd="http://www.w3.org/2001/XMLSchema" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">
  <Name>Singular_Value_Decomposition</Name>
  <!-- Software Name and Version  -->
<!-- Software Name: Singular_Value_Decomposition
    Download Link: https://pages.cs.wisc.edu/~sifakis/project_pages/
    Version: 1.2
    Notes: This is a derived work (a port), not a vendored library. The notice is kept verbatim at the top of the ported .ispc file, and a .tps file will be added next to it (pattern: Engine/Source/Runtime/Experimental/Voronoi/Private/voro++/Voro++.tps). Please confirm where the binary notice goes (the credits / notice list).
        -->
<Location>//Fortnite/Main/Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Deformable/GaussSeidelCorotatedConstraints.ispc</Location>
<Function>A small, header-only C++ implementation of the singular value decomposition (SVD) of 3x3 matrices, from the paper "Computing the Singular Value Decomposition of 3x3 matrices with minimal branching and elementary floating point operations" (McAdams, Selle, Tamstorf, Teran, Sifakis; UW-Madison TR1690, 2011). It uses a fixed number of Jacobi iterations and no data-dependent branches, so it runs efficiently on SIMD hardware.</Function>
<Eula>https://opensource.org/license/bsd-2-clause</Eula>
  <RedistributeTo>
<EndUserGroup></EndUserGroup>
    <EndUserGroup>P4</EndUserGroup>
    <EndUserGroup>Git</EndUserGroup>
  </RedistributeTo>
  <LicenseFolder>/Engine/Source/ThirdParty/Licenses</LicenseFolder>
</TpsData>
