# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# /*=============================================================================
#	LLDB Data Formatters for Unreal Types
# =============================================================================*/

import lldb
import lldb.formatters.Logger
import struct

# Uncomment the line below to have the data formatters emit debug logging
# lldb.formatters.Logger._lldb_formatters_debug_level=1

# What documentation there is for parsing values in LLDB can be found here:
# https://lldb.llvm.org/python_reference/index.html
# https://lldb.llvm.org/python_reference/lldb.SBValue-class.html

# To install:
# 1) Open Terminal and run:
#        touch ~/.lldbinit
#        open ~/.lldbinit
# 2) Add the following text to .lldbinit and save - modifying the path as appropriate:
#        settings set target.inline-breakpoint-strategy always
#        command script import "/Path/To/Epic/UE/Engine/Extras/LLDBDataFormatters/UEDataFormatters_2ByteChars.py"
# 3) Restart your debugger
#
# UEDataFormatters.py and UEDataFormatters_2ByteChars.py are identical: the
# character width of TCHAR strings is read from the debug info at runtime, so
# either file works for any platform/TCHAR configuration.

def UEReadTCharString(valobj, Addr, CharSize, NumChars):
    """Read a TCHAR string from memory and decode it using the width of the
    character type: 1 = UTF-8 (bTCHARIsUTF8 builds), 2 = UTF-16, 4 = UTF-32.
    NumChars < 0 reads up to a 1024 character cap. The result is truncated at the
    first NUL. Returns None if the memory is unreadable."""
    if Addr == 0 or Addr == lldb.LLDB_INVALID_ADDRESS or CharSize not in (1, 2, 4):
        return None
    Process = valobj.GetProcess()
    Error = lldb.SBError()
    NulChar = b'\x00' * CharSize
    def FindNul(Buffer):
        for CharIndex in range(0, len(Buffer), CharSize):
            if Buffer[CharIndex:CharIndex+CharSize] == NulChar:
                return CharIndex
        return -1
    if NumChars >= 0:
        Bytes = Process.ReadMemory(Addr, NumChars * CharSize, Error) if NumChars > 0 else b''
        if Bytes is None:
            return None
    else:
        # Unknown length: read in small chunks until a NUL or unreadable memory
        Bytes = b''
        Remaining = 1024
        while Remaining > 0:
            Chunk = Process.ReadMemory(Addr, min(Remaining, 64) * CharSize, Error)
            if not Chunk:
                # None (unreadable) or an empty read: stop rather than spin
                break
            Bytes += Chunk
            Addr += len(Chunk)
            Remaining -= len(Chunk) // CharSize
            if FindNul(Chunk) >= 0:
                break
        if not Bytes:
            return None
    NulIndex = FindNul(Bytes)
    if NulIndex >= 0:
        Bytes = Bytes[:NulIndex]
    if CharSize == 1:
        Encoding = 'utf-8'
    else:
        ByteOrder = 'le' if valobj.GetTarget().GetByteOrder() == lldb.eByteOrderLittle else 'be'
        Encoding = ('utf-16-' if CharSize == 2 else 'utf-32-') + ByteOrder
    return Bytes.decode(Encoding, 'replace')

def UETCharSummaryProvider(valobj,dict):
    Type = valobj.GetType().GetUnqualifiedType()
    if Type.IsPointerType():
        Addr = valobj.GetValueAsUnsigned(0)
        if Addr == 0:
            return 'NULL'
        Val = UEReadTCharString(valobj, Addr, Type.GetPointeeType().GetByteSize(), -1)
        return '"%s"' % Val if Val is not None else ''
    elif Type.IsArrayType():
        Val = UEReadTCharString(valobj, valobj.GetLoadAddress(), Type.GetArrayElementType().GetByteSize(), -1)
        return '"%s"' % Val if Val is not None else ''
    else:
        # A single TCHAR value (or a reference to one, which lldb reads through)
        try:
            return "'%s'" % chr(valobj.GetValueAsUnsigned(0))
        except:
            return ''

def UESignedCharSummaryProvider(valobj,dict):
    Data = valobj.GetValue()
    Val = valobj.GetSummary()
    Type = valobj.GetType().GetUnqualifiedType()
    DataVal = valobj.GetValueAsUnsigned(0)
    if DataVal == 0:
        Val = 'NULL'
    else:
        Expr = '(char*)(%s)' % Data
        ValRef = valobj.CreateValueFromExpression('string', Expr)
        Val = ValRef.GetSummary()
    return Val

def UEFStringSummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    Data = valobj.GetChildMemberWithName('Data')
    ArrayNumVal = Data.GetChildMemberWithName('ArrayNum').GetValueAsSigned(0)
    if ArrayNumVal < 0:
       return 'string=Invalid'
    elif ArrayNumVal == 0:
       return 'string=Empty'
    else:
        # The TCHAR width comes from the Data array's element type; ArrayNum
        # includes the NUL terminator
        TCharType = UEGetTemplateArgType(Data)
        CharSize = TCharType.GetByteSize() if TCharType is not None else 0
        DataAddr = UEGetAllocationDataAddr(Data.GetChildMemberWithName('AllocatorInstance'))
        Val = UEReadTCharString(valobj, DataAddr, CharSize, ArrayNumVal - 1)
        if Val is None:
            return ''
        return 'string="%s"' % Val

def UEFNameIndexToEntry(valobj, Index):
    # FNameDebugVisualizer::OffsetBits = 16
    # FNameDebugVisualizer::OffsetMask = (1 << OffsetBits) - 1 = 65535
    NameEntryExpr = '(FNameEntry*)(GNameBlocksDebug['+str(Index)+' >> 16]+((alignof(FNameEntry) * ('+str(Index)+' & 65535))))'
    NameEntry = valobj.CreateValueFromExpression('NameEntry', NameEntryExpr)
    return NameEntry

def UEFNameEntrySummaryProvider(valobj,dict):
    Header = valobj.GetChildMemberWithName('Header')
    Len = min(Header.GetChildMemberWithName('Len').GetValueAsUnsigned(0), 1023)
    if Len == 0:
        # Numbered entry: NumberedName.Id and NumberedName.Number are declared as
        # uint8[] byte arrays, so read them through memory as the typed values
        # (matches FNameEntry::GetNumberedName() and the GDB/natvis visualizers).
        NumberedName = valobj.GetChildMemberWithName('NumberedName')
        Error = lldb.SBError()
        Process = valobj.GetProcess()
        IdVal = Process.ReadUnsignedFromMemory(NumberedName.GetChildMemberWithName('Id').GetLoadAddress(), 4, Error)
        if not Error.Success():
            return ''
        NumberVal = Process.ReadUnsignedFromMemory(NumberedName.GetChildMemberWithName('Number').GetLoadAddress(), 4, Error)
        if not Error.Success():
            return ''
        BaseNameEntry = UEFNameIndexToEntry(valobj, IdVal)
        BaseName = UEFNameEntrySummaryProvider(BaseNameEntry, dict)
        if NumberVal != 0:
            return '%s_%d' % (BaseName, NumberVal-1) # BaseName will already include name= from recursion
        return BaseName
    else:
        IsWide = Header.GetChildMemberWithName('bIsWide').GetValueAsUnsigned(0)
        if IsWide:
            # The character width comes from the WideName member's element type
            WideName = valobj.GetChildMemberWithName('WideName')
            CharSize = WideName.GetType().GetArrayElementType().GetByteSize()
            if CharSize not in (2, 4):
                CharSize = 2
            Name = UEReadTCharString(valobj, WideName.GetLoadAddress(), CharSize, Len)
            if Name is None:
                return ''
        else:
            DataPtr = valobj.GetChildMemberWithName('AnsiName').GetLoadAddress()
            Data = valobj.process.ReadMemory(DataPtr,Len,lldb.SBError())
            if Data is None:
                return ''
            Name = Data.decode("utf-8", "replace")
    return 'name=%s' % Name

def UEFNameSummaryProvider(valobj,dict):
    EntryId = valobj.GetChildMemberWithName('DisplayIndex')
    if not EntryId.IsValid():
        EntryId = valobj.GetChildMemberWithName('ComparisonIndex')
    if not EntryId.IsValid():
        EntryId = valobj.GetChildMemberWithName('Index')
    IndexVal = EntryId.GetChildMemberWithName('Value').GetValueAsUnsigned(0)
    NameEntry = UEFNameIndexToEntry(valobj, IndexVal)
    Number = valobj.GetChildMemberWithName('Number')
    if not Number.IsValid():
        return UEFNameEntrySummaryProvider(NameEntry, dict)
    else:
        NameStr = UEFNameEntrySummaryProvider(NameEntry, dict)
        if not NameStr:
            return ''
        NumberVal = Number.GetValueAsUnsigned(0)
        if NumberVal != 0:
            return "'%s'_%d" % (NameStr, NumberVal-1)
        else:
            return "'%s'" % NameStr

UEUObjectBaseTypeCache = {}

def UEGetCompleteUObjectBaseType(valobj):
    Target = valobj.GetTarget()
    Key = Target.GetProcess().GetUniqueID()
    if Key not in UEUObjectBaseTypeCache:
        UEUObjectBaseTypeCache[Key] = Target.FindFirstType('UObjectBase')
    return UEUObjectBaseTypeCache[Key]

def UEUObjectBaseSummaryProvider(valobj,dict):
    Name = valobj.GetChildMemberWithName('NamePrivate')
    if not Name.IsValid():
        # The value's static type may be incomplete in this module's debug info
        # (clang limit-debug-info, common in modular builds): retry at the same
        # address with the complete UObjectBase type found target-wide
        Addr = valobj.GetValueAsUnsigned(0) if valobj.GetType().IsPointerType() else valobj.GetLoadAddress()
        BaseType = UEGetCompleteUObjectBaseType(valobj)
        if Addr != 0 and Addr != lldb.LLDB_INVALID_ADDRESS and BaseType.IsValid():
            Name = valobj.CreateValueFromAddress('Obj', Addr, BaseType).GetChildMemberWithName('NamePrivate')
    Summary = Name.GetSummary()
    if not Summary:
        # NamePrivate may be wrapped in FNameAndObjectHashIndex with the FName
        # stored in its Name member
        InnerName = Name.GetChildMemberWithName('Name')
        if InnerName.IsValid():
            Summary = InnerName.GetSummary()
    return Summary or ''

def UEFFieldClassSummaryProvider(valobj,dict):
    Name = valobj.GetChildMemberWithName('Name')
    return Name.GetSummary() or ''

def UEFFieldSummaryProvider(valobj,dict):
    Name = valobj.GetChildMemberWithName('NamePrivate')
    return Name.GetSummary() or ''

class UETWeakObjectPtrSynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj

    def num_children(self):
        logger = lldb.formatters.Logger.Logger()
        return 1

    def get_child_index(self,name):
        logger = lldb.formatters.Logger.Logger()
        return 0

    def get_child_at_index(self,index):
        logger = lldb.formatters.Logger.Logger()
        logger >> "Retrieving child %s" % index
        if self.ObjectSerialNumberVal >= 1:
            Expr = 'GCoreObjectArrayForDebugVisualizers->Objects[%s][%s].SerialNumber == %s' % (int(self.ObjectIndexVal/65536), self.ObjectIndexVal%65536, self.ObjectSerialNumberVal)
            Val = self.valobj.CreateValueFromExpression("%s" % self.ObjectIndexVal, Expr)
            Value = Val.GetValueAsUnsigned(0)
            if Value != 0:
                Expr = 'GCoreObjectArrayForDebugVisualizers->Objects[%s][%s].Object' % (int(self.ObjectIndexVal/65536), self.ObjectIndexVal%65536)
                return self.valobj.CreateValueFromExpression('Object', Expr)
            else:
                Expr = '(void*)0xDEADBEEF'
                return self.valobj.CreateValueFromExpression('Object', Expr)

        Expr = 'nullptr'
        return self.valobj.CreateValueFromExpression('Object', Expr)

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        try:
            self.ObjectSerialNumber = self.valobj.GetChildMemberWithName('ObjectSerialNumber')
            self.ObjectSerialNumberVal = self.ObjectSerialNumber.GetValueAsSigned(0)
            self.ObjectIndex = self.valobj.GetChildMemberWithName('ObjectIndex')
            self.ObjectIndexVal = self.ObjectIndex.GetValueAsSigned(0)
        except:
            pass

    def has_children(self):
            return True

def UEFWeakObjectPtrSummaryProvider(valobj,dict):
    ObjectSerialNumber = valobj.GetChildMemberWithName('ObjectSerialNumber')
    ObjectSerialNumberVal = ObjectSerialNumber.GetValueAsSigned(0)
    if ObjectSerialNumberVal < 1:
        return 'object=nullptr'
    ObjectIndex = valobj.GetChildMemberWithName('ObjectIndex')
    ObjectIndexVal = ObjectIndex.GetValueAsSigned(0)
    Expr = 'GCoreObjectArrayForDebugVisualizers->Objects[%s][%s].SerialNumber == %s' % (int(ObjectIndexVal/65536), ObjectIndexVal%65536, ObjectSerialNumberVal)
    Val = valobj.CreateValueFromExpression('%s' % ObjectIndexVal, Expr)
    ValRef = Val.GetValueAsUnsigned(0)
    if ValRef == 0:
        return 'object=STALE'
    else:
        Expr = 'GCoreObjectArrayForDebugVisualizers->Objects[%s][%s].Object' % (int(ObjectIndexVal/65536), ObjectIndexVal%65536)
        Val = valobj.CreateValueFromExpression("%s" % ObjectIndexVal, Expr)
        return 'object=' + Val.GetValue()

# ------------------------------------------------------------------------------
# Container helpers shared by the synthetic providers below. These mirror the
# helpers in Engine/Extras/GDBPrinters/UEPrinters.py (get_allocation_data etc.)
# but resolve everything to load addresses so element access works on core
# dumps and does not depend on expression evaluation.
#

def UEGetAllocationDataAddr(AllocatorInstance):
    """Return the load address of an allocator's allocation, handling the heap
    (Data), inline (InlineData) and inline-with-secondary-spill allocator shapes."""
    if not AllocatorInstance.IsValid():
        return 0
    if AllocatorInstance.GetType().IsReferenceType():
        AllocatorInstance = AllocatorInstance.Dereference()
    Data = AllocatorInstance.GetChildMemberWithName('Data')
    if Data.IsValid():
        return Data.GetValueAsUnsigned(0)
    SecondaryData = AllocatorInstance.GetChildMemberWithName('SecondaryData')
    if SecondaryData.IsValid():
        SecondaryDataData = SecondaryData.GetChildMemberWithName('Data')
        if SecondaryDataData.IsValid() and SecondaryDataData.GetValueAsUnsigned(0) != 0:
            return SecondaryDataData.GetValueAsUnsigned(0)
    InlineData = AllocatorInstance.GetChildMemberWithName('InlineData')
    if InlineData.IsValid():
        Addr = InlineData.GetLoadAddress()
        if Addr != lldb.LLDB_INVALID_ADDRESS:
            return Addr
    return 0

def UEGetTemplateArgType(valobj, Index=0):
    Type = valobj.GetType().GetUnqualifiedType()
    if Type.IsReferenceType():
        Type = Type.GetDereferencedType()
    elif Type.IsPointerType():
        Type = Type.GetPointeeType()
    if Type.GetNumberOfTemplateArguments() > Index:
        return Type.GetTemplateArgumentType(Index)
    return None

def UEReadBitWords(valobj, BitsAddr, NumBits):
    """Read the uint32 words backing a TBitArray allocation. Returns a tuple of
    words or None on failure."""
    if BitsAddr == 0 or BitsAddr == lldb.LLDB_INVALID_ADDRESS or NumBits <= 0:
        return None
    NumWords = (NumBits + 31) // 32
    Error = lldb.SBError()
    Bytes = valobj.GetProcess().ReadMemory(BitsAddr, NumWords * 4, Error)
    if not Error.Success() or Bytes is None:
        return None
    Prefix = '<' if valobj.GetTarget().GetByteOrder() == lldb.eByteOrderLittle else '>'
    return struct.unpack(Prefix + str(NumWords) + 'I', Bytes)

class UESparseArrayImpl:
    """Shared element access for TSparseArray and the sparse TSet/TMap layouts.
    Skips free slots via AllocationFlags; the element stride comes from the
    FElementOrFreeListLink type and the element payload lives at offset 0."""

    def __init__(self, valobj, SparseArray, DisplayType):
        self.valobj = valobj
        self.OccupiedSlots = None # None means no holes: slot == child index
        self.NumChildren = 0
        self.DataAddr = 0
        self.ElementStride = 0
        self.ElementType = DisplayType
        if not SparseArray.IsValid() or DisplayType is None:
            return
        Data = SparseArray.GetChildMemberWithName('Data')
        ArrayNum = Data.GetChildMemberWithName('ArrayNum').GetValueAsSigned(0)
        if ArrayNum <= 0:
            return
        InternalType = UEGetTemplateArgType(Data)
        self.ElementStride = InternalType.GetByteSize() if InternalType is not None else 0
        if self.ElementStride == 0:
            return
        self.DataAddr = UEGetAllocationDataAddr(Data.GetChildMemberWithName('AllocatorInstance'))
        NumFreeIndices = SparseArray.GetChildMemberWithName('NumFreeIndices').GetValueAsSigned(0)
        if NumFreeIndices <= 0:
            self.NumChildren = ArrayNum
            return
        AllocationFlags = SparseArray.GetChildMemberWithName('AllocationFlags')
        Words = UEReadBitWords(self.valobj, UEGetAllocationDataAddr(AllocationFlags.GetChildMemberWithName('AllocatorInstance')), ArrayNum)
        if Words is None:
            return
        self.OccupiedSlots = [Slot for Slot in range(ArrayNum) if (Words[Slot // 32] >> (Slot % 32)) & 1]
        self.NumChildren = len(self.OccupiedSlots)

    def num_children(self):
        return self.NumChildren

    def get_child_index(self, name):
        try:
            Slot = int(name.lstrip('[').rstrip(']'))
            if self.OccupiedSlots is None:
                return Slot
            return self.OccupiedSlots.index(Slot)
        except:
            return None

    def get_child_at_index(self, index):
        if index < 0 or index >= self.NumChildren or self.DataAddr == 0:
            return None
        Slot = index if self.OccupiedSlots is None else self.OccupiedSlots[index]
        return self.valobj.CreateValueFromAddress('[%d]' % Slot, self.DataAddr + Slot * self.ElementStride, self.ElementType)

class UECompactSetImpl:
    """Shared element access for the compact TSet/TMap layouts: a dense array of
    NumElements elements with the hash table stored past the elements."""

    def __init__(self, valobj, SetValobj, DisplayType):
        self.valobj = valobj
        self.NumChildren = 0
        self.DataAddr = 0
        self.ElementStride = 0
        self.ElementType = DisplayType
        if DisplayType is None:
            return
        self.ElementStride = DisplayType.GetByteSize()
        if self.ElementStride == 0:
            return
        self.NumChildren = max(SetValobj.GetChildMemberWithName('NumElements').GetValueAsSigned(0), 0)
        self.DataAddr = UEGetAllocationDataAddr(SetValobj.GetChildMemberWithName('Elements'))

    def num_children(self):
        return self.NumChildren

    def get_child_index(self, name):
        try:
            return int(name.lstrip('[').rstrip(']'))
        except:
            return None

    def get_child_at_index(self, index):
        if index < 0 or index >= self.NumChildren or self.DataAddr == 0:
            return None
        return self.valobj.CreateValueFromAddress('[%d]' % index, self.DataAddr + index * self.ElementStride, self.ElementType)

def UEMakeSetImpl(valobj, SetValobj):
    """Build the right element access impl for a set-like value. TSet is define-
    injected as either the compact or the sparse class, so resolve the layout at
    runtime from the members that are present (matches the GDB TSetPrinter)."""
    if not SetValobj.IsValid():
        return None
    ElementType = UEGetTemplateArgType(SetValobj)
    if SetValobj.GetChildMemberWithName('NumElements').IsValid():
        return UECompactSetImpl(valobj, SetValobj, ElementType)
    return UESparseArrayImpl(valobj, SetValobj.GetChildMemberWithName('Elements'), ElementType)

def UESetLikeSummary(SetValobj):
    NumElements = SetValobj.GetChildMemberWithName('NumElements')
    if NumElements.IsValid():
        Num = NumElements.GetValueAsSigned(0)
        Max = SetValobj.GetChildMemberWithName('MaxElements').GetValueAsSigned(0)
    else:
        Elements = SetValobj.GetChildMemberWithName('Elements')
        Data = Elements.GetChildMemberWithName('Data')
        Num = Data.GetChildMemberWithName('ArrayNum').GetValueAsSigned(0) - Elements.GetChildMemberWithName('NumFreeIndices').GetValueAsSigned(0)
        Max = Data.GetChildMemberWithName('ArrayMax').GetValueAsSigned(0)
    if Num == 0:
        return 'empty'
    return 'Num=%d Max=%d' % (Num, Max)

# ------------------------------------------------------------------------------
# TArray
#
class UEArraySynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj

    def num_children(self):
        return self.NumNativeChildren + self.ArrayNumVal

    def get_child_index(self,name):
        try:
            return self.NumNativeChildren + int(name.lstrip('[').rstrip(']'))
        except:
            return self.valobj.GetIndexOfChildWithName(name)

    def get_child_at_index(self,index):
        logger = lldb.formatters.Logger.Logger()
        logger >> "Retrieving child %s" % index
        if index < 0:
            return None
        if index < self.NumNativeChildren:
            return self.valobj.GetChildAtIndex(index)
        index -= self.NumNativeChildren
        if index >= self.ArrayNumVal or self.DataAddr == 0:
            return None
        return self.valobj.CreateValueFromAddress('[%d]' % index, self.DataAddr + index * self.ElementTypeSize, self.ElementType)

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        self.NumNativeChildren = 0
        self.ArrayNumVal = 0
        self.DataAddr = 0
        self.ElementType = None
        self.ElementTypeSize = 0
        try:
            self.NumNativeChildren = self.valobj.GetNumChildren()
            self.ArrayNumVal = max(self.valobj.GetChildMemberWithName('ArrayNum').GetValueAsSigned(0), 0)
            self.ElementType = UEGetTemplateArgType(self.valobj)
            self.ElementTypeSize = self.ElementType.GetByteSize() if self.ElementType is not None else 0
            if self.ElementTypeSize == 0:
                self.ArrayNumVal = 0
                return
            self.DataAddr = UEGetAllocationDataAddr(self.valobj.GetChildMemberWithName('AllocatorInstance'))
        except:
            logger >> "UEArraySynthProvider::update failed accessing members"
            pass

    def has_children(self):
        return True

def UEArraySummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    Num = valobj.GetChildMemberWithName('ArrayNum').GetValueAsSigned(0)
    if Num < 0:
        return 'Invalid'
    if Num == 0:
        return 'empty'
    Max = valobj.GetChildMemberWithName('ArrayMax').GetValueAsSigned(0)
    return 'Num=%d Max=%d' % (Num, Max)

# ------------------------------------------------------------------------------
# TBitArray
#
class UEBitArraySynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj

    def num_children(self):
        return self.NumBitsVal

    def get_child_index(self,name):
        try:
            return int(name.lstrip('[').rstrip(']'))
        except:
            return None

    def get_child_at_index(self,index):
        logger = lldb.formatters.Logger.Logger()
        logger >> "Retrieving child %s" % index
        if index < 0 or index >= self.NumBitsVal or self.DataAddr == 0:
            return None
        Error = lldb.SBError()
        Word = self.valobj.GetProcess().ReadUnsignedFromMemory(self.DataAddr + (index // 32) * 4, 4, Error)
        if not Error.Success():
            return None
        BitVal = (Word >> (index % 32)) & 1
        Target = self.valobj.GetTarget()
        Data = lldb.SBData.CreateDataFromUInt32Array(Target.GetByteOrder(), Target.GetAddressByteSize(), [BitVal])
        return self.valobj.CreateValueFromData('[%d]' % index, Data, Target.GetBasicType(lldb.eBasicTypeUnsignedInt))

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        self.NumBitsVal = 0
        self.DataAddr = 0
        try:
            self.NumBitsVal = max(self.valobj.GetChildMemberWithName('NumBits').GetValueAsSigned(0), 0)
            self.DataAddr = UEGetAllocationDataAddr(self.valobj.GetChildMemberWithName('AllocatorInstance'))
        except:
            pass

    def has_children(self):
        return True

def UEBitArraySummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    Num = valobj.GetChildMemberWithName('NumBits').GetValueAsSigned(0)
    if Num == 0:
        return 'empty'
    Max = valobj.GetChildMemberWithName('MaxBits').GetValueAsSigned(0)
    return 'Num=%d Max=%d' % (Num, Max)

# ------------------------------------------------------------------------------
# TSparseArray
#
class UESparseArraySynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj
        self.Impl = None

    def num_children(self):
        return self.Impl.num_children() if self.Impl is not None else 0

    def get_child_index(self,name):
        return self.Impl.get_child_index(name) if self.Impl is not None else None

    def get_child_at_index(self,index):
        logger = lldb.formatters.Logger.Logger()
        logger >> "Retrieving child %s" % index
        return self.Impl.get_child_at_index(index) if self.Impl is not None else None

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        try:
            self.Impl = UESparseArrayImpl(self.valobj, self.valobj, UEGetTemplateArgType(self.valobj))
        except:
            self.Impl = None

    def has_children(self):
        return True

def UESparseArraySummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    Data = valobj.GetChildMemberWithName('Data')
    Num = Data.GetChildMemberWithName('ArrayNum').GetValueAsSigned(0) - valobj.GetChildMemberWithName('NumFreeIndices').GetValueAsSigned(0)
    if Num == 0:
        return 'empty'
    Max = Data.GetChildMemberWithName('ArrayMax').GetValueAsSigned(0)
    return 'Num=%d Max=%d' % (Num, Max)

# ------------------------------------------------------------------------------
# TChunkedArray
#
class UEChunkedArraySynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj

    def num_children(self):
        return self.NumElementsVal

    def get_child_index(self,name):
        try:
            return int(name.lstrip('[').rstrip(']'))
        except:
            return None

    def get_child_at_index(self,index):
        logger = lldb.formatters.Logger.Logger()
        logger >> "Retrieving child %s" % index
        if index < 0 or index >= self.NumElementsVal or self.ChunkPtrsAddr == 0 or self.NumElementsPerChunk == 0:
            return None
        Error = lldb.SBError()
        ChunkPtr = self.valobj.GetProcess().ReadPointerFromMemory(self.ChunkPtrsAddr + (index // self.NumElementsPerChunk) * self.PtrSize, Error)
        if not Error.Success() or ChunkPtr == 0:
            return None
        return self.valobj.CreateValueFromAddress('[%d]' % index, ChunkPtr + (index % self.NumElementsPerChunk) * self.ElementTypeSize, self.ElementType)

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        self.NumElementsVal = 0
        self.ChunkPtrsAddr = 0
        self.NumElementsPerChunk = 0
        self.ElementType = None
        self.ElementTypeSize = 0
        self.PtrSize = 8
        try:
            self.NumElementsVal = max(self.valobj.GetChildMemberWithName('NumElements').GetValueAsSigned(0), 0)
            self.ElementType = UEGetTemplateArgType(self.valobj)
            self.ElementTypeSize = self.ElementType.GetByteSize() if self.ElementType is not None else 0
            if self.ElementTypeSize == 0:
                self.NumElementsVal = 0
                return
            # The chunk capacity comes from the FChunk type rather than evaluating
            # sizeof() expressions; Chunks is a TIndirectArray<FChunk> wrapping a
            # TArray<void*> member named Array.
            Chunks = self.valobj.GetChildMemberWithName('Chunks')
            ChunkType = UEGetTemplateArgType(Chunks)
            self.NumElementsPerChunk = (ChunkType.GetByteSize() // self.ElementTypeSize) if ChunkType is not None else 0
            ChunksArray = Chunks.GetChildMemberWithName('Array')
            self.ChunkPtrsAddr = UEGetAllocationDataAddr(ChunksArray.GetChildMemberWithName('AllocatorInstance'))
            self.PtrSize = self.valobj.GetTarget().GetAddressByteSize()
        except:
            pass

    def has_children(self):
        return True

def UEChunkedArraySummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    Num = valobj.GetChildMemberWithName('NumElements').GetValueAsSigned(0)
    if Num == 0:
        return 'empty'
    return 'Num=%d' % Num

# ------------------------------------------------------------------------------
# TSet - resolved to either the sparse or the compact layout at runtime
#
class UESetSynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj
        self.Impl = None

    def num_children(self):
        return self.Impl.num_children() if self.Impl is not None else 0

    def get_child_index(self,name):
        return self.Impl.get_child_index(name) if self.Impl is not None else None

    def get_child_at_index(self,index):
        logger = lldb.formatters.Logger.Logger()
        logger >> "Retrieving child %s" % index
        return self.Impl.get_child_at_index(index) if self.Impl is not None else None

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        try:
            self.Impl = UEMakeSetImpl(self.valobj, self.valobj)
        except:
            self.Impl = None

    def has_children(self):
        return True

def UESetSummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    return UESetLikeSummary(valobj)

# ------------------------------------------------------------------------------
# TMap - a set of TPair<Key, Value> named Pairs; children are labelled with the
# key summary like the GDB printer
#
class UEMapSynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj
        self.Impl = None

    def num_children(self):
        return self.Impl.num_children() if self.Impl is not None else 0

    def get_child_index(self,name):
        return self.Impl.get_child_index(name) if self.Impl is not None else None

    def get_child_at_index(self,index):
        logger = lldb.formatters.Logger.Logger()
        logger >> "Retrieving child %s" % index
        if self.Impl is None:
            return None
        Child = self.Impl.get_child_at_index(index)
        if Child is None:
            return None
        Key = Child.GetChildMemberWithName('Key')
        if Key.IsValid():
            KeyStr = Key.GetSummary()
            if not KeyStr:
                KeyStr = Key.GetValue()
            if KeyStr:
                Addr = Child.GetLoadAddress()
                if Addr != lldb.LLDB_INVALID_ADDRESS:
                    return self.valobj.CreateValueFromAddress('[%s]' % KeyStr, Addr, Child.GetType())
        return Child

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        try:
            self.Impl = UEMakeSetImpl(self.valobj, self.valobj.GetChildMemberWithName('Pairs'))
        except:
            self.Impl = None

    def has_children(self):
        return True

def UEMapSummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    return UESetLikeSummary(valobj.GetChildMemberWithName('Pairs'))

# ------------------------------------------------------------------------------
# TPair / TTuple - present the Key/Value members directly instead of the
# TTupleBase element base classes
#
class UEPairSynthProvider:

    def __init__(self, valobj, dict):
        logger = lldb.formatters.Logger.Logger()
        self.valobj = valobj
        self.HasKeyValue = False

    def num_children(self):
        return 2 if self.HasKeyValue else self.valobj.GetNumChildren()

    def get_child_index(self,name):
        if self.HasKeyValue:
            if name == 'Key':
                return 0
            if name == 'Value':
                return 1
            return None
        return self.valobj.GetIndexOfChildWithName(name)

    def get_child_at_index(self,index):
        if self.HasKeyValue:
            if index == 0:
                return self.Key
            if index == 1:
                return self.Value
            return None
        return self.valobj.GetChildAtIndex(index)

    def update(self):
        logger = lldb.formatters.Logger.Logger()
        self.Key = self.valobj.GetChildMemberWithName('Key')
        self.Value = self.valobj.GetChildMemberWithName('Value')
        self.HasKeyValue = self.Key.IsValid() and self.Value.IsValid()

    def has_children(self):
        return True

# ------------------------------------------------------------------------------
# FPrimaryAssetId
#
def UEFPrimaryAssetIdSummaryProvider(valobj,dict):
    valobj = valobj.GetNonSyntheticValue()
    TypeName = valobj.GetChildMemberWithName('PrimaryAssetType').GetChildMemberWithName('Name')
    AssetName = valobj.GetChildMemberWithName('PrimaryAssetName')
    def RemoveQuotes(Name):
        Summary = Name.GetSummary()
        return Summary.strip("'").strip('"') if Summary else '<invalid>'
    return '%s:%s' % (RemoveQuotes(TypeName), RemoveQuotes(AssetName))

def __lldb_init_module(debugger,dict):
    # Registrations reference this module by __name__ so the file works under
    # either of its two install names
    def AddSummary(Function, TypeSpec):
        debugger.HandleCommand('type summary add -F %s.%s %s -w UEDataFormatters' % (__name__, Function.__name__, TypeSpec))

    def AddSynthetic(ProviderClass, TypeRegex):
        debugger.HandleCommand('type synthetic add -l %s.%s -x "%s" -w UEDataFormatters' % (__name__, ProviderClass.__name__, TypeRegex))

    AddSummary(UETCharSummaryProvider, '-e TCHAR')
    AddSummary(UESignedCharSummaryProvider, '-e "signed char *"')
    AddSummary(UEFStringSummaryProvider, '-e -x "FString$"')
    AddSummary(UEFNameEntrySummaryProvider, '-e -x "FNameEntry$"')
    AddSummary(UEFNameSummaryProvider, '-e -x "FName$"')
    AddSummary(UEFNameSummaryProvider, '-e -x "FMinimalName$"')
    AddSummary(UEUObjectBaseSummaryProvider, '-e UObject')
    AddSummary(UEUObjectBaseSummaryProvider, '-e UObjectBase')
    AddSummary(UEUObjectBaseSummaryProvider, '-e UObjectBaseUtility')
    AddSummary(UEUObjectBaseSummaryProvider, '-e UClass')
    AddSummary(UEFFieldClassSummaryProvider, '-e FFieldClass')
    AddSummary(UEFFieldSummaryProvider, '-e FField')
    AddSummary(UEFWeakObjectPtrSummaryProvider, '-e FWeakObjectPtr')
    AddSummary(UEFPrimaryAssetIdSummaryProvider, '-e -x "FPrimaryAssetId$"')
    AddSynthetic(UETWeakObjectPtrSynthProvider, 'TWeakObjectPtr<.+>$')
    AddSynthetic(UETWeakObjectPtrSynthProvider, 'TAutoWeakObjectPtr<.+>$')
    AddSynthetic(UEArraySynthProvider, 'TArray<.+,.+>$')
    AddSummary(UEArraySummaryProvider, '-e -x "TArray<.+>$"')
    AddSynthetic(UEBitArraySynthProvider, 'TBitArray<.+>$')
    AddSummary(UEBitArraySummaryProvider, '-e -x "TBitArray<.+>$"')
    AddSynthetic(UESparseArraySynthProvider, 'TSparseArray<.+>$')
    AddSummary(UESparseArraySummaryProvider, '-e -x "TSparseArray<.+>$"')
    AddSynthetic(UEChunkedArraySynthProvider, 'TChunkedArray<.+>$')
    AddSummary(UEChunkedArraySummaryProvider, '-e -x "TChunkedArray<.+>$"')
    for SetPattern in ['TSet<.+>$', 'TSparseSet<.+>$', 'TCompactSet<.+>$']:
        AddSynthetic(UESetSynthProvider, SetPattern)
        AddSummary(UESetSummaryProvider, '-e -x "%s"' % SetPattern)
    for MapPattern in ['TMap<.+>$', 'TMapBase<.+>$', 'TSortableMapBase<.+>$',
                       'TSparseMap<.+>$', 'TSparseMapBase<.+>$', 'TSortableSparseMapBase<.+>$',
                       'TCompactMap<.+>$', 'TCompactMapBase<.+>$', 'TSortableCompactMapBase<.+>$']:
        AddSynthetic(UEMapSynthProvider, MapPattern)
        AddSummary(UEMapSummaryProvider, '-e -x "%s"' % MapPattern)
    AddSynthetic(UEPairSynthProvider, 'TPair<.+,.+>$')
    AddSynthetic(UEPairSynthProvider, 'TTuple<.+,.+>$')
    debugger.HandleCommand("type category enable UEDataFormatters")
