/*******************************************************

   CoolReader Engine

   lvtinydom.cpp: fast and compact XML DOM tree

   (c) Vadim Lopatin, 2000-2011
   This source code is distributed under the terms of
   GNU General Public License
   See LICENSE file for details

*******************************************************/


/// Change this in case of incompatible changes in XML parsing or DOM
// building that could result in XPATHs being different than previously
// (this could make saved bookmarks and highlights, made with a previous
// version, not found in the DOM built with a newer version.
// Users of this library can request the old behaviour by setting
// gDOMVersionRequested to an older version to request the old (possibly
// buggy) behaviour.
#define DOM_VERSION_CURRENT 20260812

// Also defined in include/lvtinydom.h
#define DOM_VERSION_WITH_NORMALIZED_XPOINTERS 20200223

// Changes:
// 20100101 to 20180502: historical version
//
// 20180503: fixed <BR> that were previously converted to <P> because
// of a fix for "bad LIB.RU books" being applied in any case. This
// could prevent the style of the container to be applied on HTML
// sub-parts after a <BR>, or the style of <P> (with text-indent) to
// be applied after a <BR>.
//
// 20180524: changed default rendering of:
//   <li> (and css 'display:list-item') from css_d_list_item_legacy to css_d_list_item_block
//   <cite> from css_d_block to css_d_inline (inline in HTML, block in FB2, ensured by fb2.css)
//   <style> from css_d_inline to css_d_none (invisible in HTML)
// Changed also the default display: value for base elements (and so
// for unknown elements) from css_d_inherit to css_d_inline, and disable
// inheritance for the display: property, as per specs.
// See https://developer.mozilla.org/en-US/docs/Web/CSS/display
// (Initial value: inline; Inherited: no)
//
// 20180528: clean epub.css from class name based declarations
//   added support for style property -cr-ignore-if-dom-version-greater-or-equal: 20180528;
//   to ignore the whole declaration with newer gDOMVersionRequested.
//   Use it to keep class name based declarations that involve display:
//   so to not break previous DOM
// Also: fb2def.h updates
//   Changed some elements from XS_TAG1 to XS_TAG1T (<hr>, <ul>, <ol>,
//   <dl>, <output>, <section>, <svg>), so any text node direct child is
//   now displayed instead of just being dropped (all browsers do display
//   such child text nodes).
//   Also no more hide the <form> element content, as it may contain
//   textual information.
//   Also change <code> from 'white-space: pre' to 'normal', like browsers do
//   Added missing block elements from HTML specs so they are correctly
//   displayed as 'block' instead of the new default of 'inline'.
//
// (20190703: added support for CSS float: and clear: which may
// insert <floatBox> elements in the DOM tree. Bus as this is
// toggable, and legacy rendering is available, no need to limit
// their support to some DOM_VERSION. So no bump needed.)
//
// (20200110: added support for CSS display: inline-block and inline-table,
// which may insert <inlineBox> elements in the DOM tree. Bus as this is
// toggable, and legacy rendering is available, no need to limit
// their support to some DOM_VERSION. So no bump needed.)
//
// 20200223: normalized XPointers/XPATHs, by using createXPointerV2()
// and toStringV2(), that should ensure XPointers survive changes
// in style->display and the insertion or removal of autoBoxing,
// floatBox and inlineBox.
// (Older gDOMVersionRequested will keep using createXPointerV1()
// and toStringV1() to have non-normalized XPointers still working.)
// (20200223: added toggable auto completion of incomplete tables by
// wrapping some elements in a new <tabularBox>.)
//
// 20200824: added more HTML5 elements, and HTML parser changes
// to be (only a little bit) more HTML5 conformant
//
// 20210904: per HTML specs, strip a leading newline character
// immediately following the <pre> or <textarea> element start tag
//
// 20240114: we now parse and create a <DocFragment> for all items in the
// EPUB <spine>, and not only those with media-type="application/xhtml+xml".
// This means we can insert <DocFragment> in the DOM that wouldn't be here
// before, and risk DocFragment[index] in xpointers to get the index shifted.
//
// 20260812: XPointers serialized by toStringV2() now always emit an
// explicit [1] for the first sibling element of its kind. This avoids
// costly forward sibling scans.
// Also allows MOBI documents to inject a standalone <a> marker inside text
// for resolving 'filepos' links (which may split a text node).

#include "crsetup.h"

extern const int gDOMVersionCurrent = DOM_VERSION_CURRENT;

/// change in case of incompatible changes in swap/cache file format to avoid using incompatible swap file
// increment to force complete reload/reparsing of old file
#define CACHE_FILE_FORMAT_VERSION "3.05.84k"
/// increment following value to force re-formatting of old book after load
#define FORMATTING_VERSION_ID 0x0036

#ifndef DOC_DATA_COMPRESSION_LEVEL
/// data compression level (0=no compression, 1=fast compressions, 3=normal compression)
// Note: keep this above 1, toggling between compression and no-compression
// can be done at run time by calling compressCachedData(false)
#define DOC_DATA_COMPRESSION_LEVEL 1 // 0, 1, 3 (0=no compression)
#endif

#ifndef STREAM_AUTO_SYNC_SIZE
#define STREAM_AUTO_SYNC_SIZE 300000
#endif //STREAM_AUTO_SYNC_SIZE

//=====================================================
// Document data caching parameters
//=====================================================

#ifndef DOC_BUFFER_SIZE
#define DOC_BUFFER_SIZE 0x00A00000UL // default buffer size
#endif

#if DOC_BUFFER_SIZE >= 0x7FFFFFFFUL
#error DOC_BUFFER_SIZE value is too large. This results in integer overflow.
#endif

//--------------------------------------------------------
// cache memory sizes
//--------------------------------------------------------
#ifndef ENABLED_BLOCK_WRITE_CACHE
#define ENABLED_BLOCK_WRITE_CACHE 1
#endif

#define WRITE_CACHE_TOTAL_SIZE    (10*DOC_BUFFER_SIZE/100)

#define TEXT_CACHE_UNPACKED_SPACE (25*DOC_BUFFER_SIZE/100)
#define TEXT_CACHE_CHUNK_SIZE     0x008000 // 32K
#define ELEM_CACHE_UNPACKED_SPACE (45*DOC_BUFFER_SIZE/100)
#define ELEM_CACHE_CHUNK_SIZE     0x004000 // 16K
#define RECT_CACHE_UNPACKED_SPACE (45*DOC_BUFFER_SIZE/100)
#define RECT_CACHE_CHUNK_SIZE     0x00F000 // 64K
#define STYLE_CACHE_UNPACKED_SPACE (10*DOC_BUFFER_SIZE/100)
#define STYLE_CACHE_CHUNK_SIZE    0x00C000 // 48K
//--------------------------------------------------------

#define COMPRESS_NODE_DATA          true
#define COMPRESS_NODE_STORAGE_DATA  true
#define COMPRESS_MISC_DATA          true
#define COMPRESS_PAGES_DATA         true
#define COMPRESS_TOC_DATA           true
#define COMPRESS_PAGEMAP_DATA       true
#define COMPRESS_STYLE_DATA         true

//#define CACHE_FILE_SECTOR_SIZE 4096
#define CACHE_FILE_SECTOR_SIZE 1024
#define CACHE_FILE_WRITE_BLOCK_PADDING 1

/// set t 1 to log storage reads/writes
#define DEBUG_DOM_STORAGE 0
//#define TRACE_AUTOBOX
/// set to 1 to enable crc check of all blocks of cache file on open
#ifndef ENABLE_CACHE_FILE_CONTENTS_VALIDATION
#define ENABLE_CACHE_FILE_CONTENTS_VALIDATION 1
#endif

#define RECT_DATA_CHUNK_ITEMS_SHIFT 11
#define STYLE_DATA_CHUNK_ITEMS_SHIFT 12

// calculated parameters
#define WRITE_CACHE_BLOCK_SIZE 0x4000
#define WRITE_CACHE_BLOCK_COUNT (WRITE_CACHE_TOTAL_SIZE/WRITE_CACHE_BLOCK_SIZE)
#define TEST_BLOCK_STREAM 0

#define RECT_DATA_CHUNK_ITEMS (1<<RECT_DATA_CHUNK_ITEMS_SHIFT)
#define RECT_DATA_CHUNK_SIZE (RECT_DATA_CHUNK_ITEMS*sizeof(lvdomElementFormatRec))
#define RECT_DATA_CHUNK_MASK (RECT_DATA_CHUNK_ITEMS-1)

#define STYLE_DATA_CHUNK_ITEMS (1<<STYLE_DATA_CHUNK_ITEMS_SHIFT)
#define STYLE_DATA_CHUNK_SIZE (STYLE_DATA_CHUNK_ITEMS*sizeof(ldomNodeStyleInfo))
#define STYLE_DATA_CHUNK_MASK (STYLE_DATA_CHUNK_ITEMS-1)


#define STYLE_HASH_TABLE_SIZE     512
#define FONT_HASH_TABLE_SIZE      256


static const char COMPRESSED_CACHE_FILE_MAGIC[] = "CoolReader 3 Cache"
                                       " File v" CACHE_FILE_FORMAT_VERSION ": "
                                       "c0"
                                       "m1"
                                        "\n";

static const char UNCOMPRESSED_CACHE_FILE_MAGIC[] = "CoolReader 3 Cache"
                                       " File v" CACHE_FILE_FORMAT_VERSION ": "
                                       "c0"
                                       "m0"
                                        "\n";

#define CACHE_FILE_MAGIC_SIZE 40

enum CacheFileBlockType {
    CBT_FREE = 0,
    CBT_INDEX = 1,
    CBT_TEXT_DATA,
    CBT_ELEM_DATA,
    CBT_RECT_DATA, //4
    CBT_ELEM_STYLE_DATA,
    CBT_MAPS_DATA,
    CBT_PAGE_DATA, //7
    CBT_PROP_DATA,
    CBT_NODE_INDEX,
    CBT_ELEM_NODE,
    CBT_TEXT_NODE,
    CBT_REND_PARAMS, //12
    CBT_TOC_DATA,
    CBT_PAGEMAP_DATA,
    CBT_STYLE_DATA,
    CBT_BLOB_INDEX, //16
    CBT_BLOB_DATA,
    CBT_FONT_DATA  //18
};


#include <stdlib.h>
#include <string.h>
#include "../include/lvstring.h"
#include "../include/lvtinydom.h"
#include "../include/fb2def.h"
#if BUILD_LITE!=1
#include "../include/lvrend.h"
#include "../include/chmfmt.h"
#endif
#include "../include/crtest.h"
#include <stddef.h>
#include <math.h>
#if (USE_ZSTD == 1)
#include <zstd.h>
#else
#include <zlib.h>

#define PACK_BUF_SIZE 0x10000
#define UNPACK_BUF_SIZE 0x40000
#endif
#include <xxhash.h>
#include <lvtextfm.h>
#include "../include/lvdocviewprops.h"
#include "../include/renderutil.h"
#if USE_UTF8PROC == 1
#include <utf8proc.h>
#endif


// define to store new text nodes as persistent text, instead of mutable
#define USE_PERSISTENT_TEXT 1

#if USE_SRELL_REGEX==1
#define SRELL_NO_UNICODE_DATA
#include <srell.hpp>
#endif

// default is to compress to use smaller cache files (but slower rendering
// and page turns with big documents)
static bool _compressCachedData = true;
void compressCachedData(bool enable) {
	_compressCachedData = enable;
}

// default is to use the TEXT_CACHE_UNPACKED_SPACE & co defined above as is
static float _storageMaxUncompressedSizeFactor = 1;
void setStorageMaxUncompressedSizeFactor(float factor) {
	_storageMaxUncompressedSizeFactor = factor;
}

static bool _enableCacheFileContentsValidation = (bool)ENABLE_CACHE_FILE_CONTENTS_VALIDATION;
void enableCacheFileContentsValidation(bool enable) {
	_enableCacheFileContentsValidation = enable;
}

static int _nextDocumentIndex = 0;
ldomDocument * ldomNode::_documentInstances[MAX_DOCUMENT_INSTANCE_COUNT] = {NULL,};

/// adds document to list, returns ID of allocated document, -1 if no space in instance array
int ldomNode::registerDocument( ldomDocument * doc )
{
    for ( int i=0; i<MAX_DOCUMENT_INSTANCE_COUNT; i++ ) {
        if ( _nextDocumentIndex<0 || _nextDocumentIndex>=MAX_DOCUMENT_INSTANCE_COUNT )
            _nextDocumentIndex = 0;
        if ( _documentInstances[_nextDocumentIndex]==NULL) {
            _documentInstances[_nextDocumentIndex] = doc;
            CRLog::info("ldomNode::registerDocument() - new index = %d", _nextDocumentIndex);
            return _nextDocumentIndex++;
        }
        _nextDocumentIndex++;
    }
    return -1;
}

/// removes document from list
void ldomNode::unregisterDocument( ldomDocument * doc )
{
    for ( int i=0; i<MAX_DOCUMENT_INSTANCE_COUNT; i++ ) {
        if ( _documentInstances[i]==doc ) {
            CRLog::info("ldomNode::unregisterDocument() - for index %d", i);
            _documentInstances[i] = NULL;
        }
    }
}

/// mutable text node
class ldomTextNode
{
    lUInt32 _parentIndex;
    lString8 _text;
public:

    lUInt32 getParentIndex()
    {
        return _parentIndex;
    }

    void setParentIndex( lUInt32 n )
    {
        _parentIndex = n;
    }

    ldomTextNode( lUInt32 parentIndex, const lString8 & text )
    : _parentIndex(parentIndex), _text(text)
    {
    }

    lString8 getText()
    {
        return _text;
    }

    lString32 getText32()
    {
        return Utf8ToUnicode(_text);
    }

    void setText( const lString8 & s )
    {
        _text = s;
    }

    void setText( const lString32 & s )
    {
        _text = UnicodeToUtf8(s);
    }
};

#define LASSERT(x) \
    if (!(x)) crFatalError(1111, "assertion failed: " #x)

//#define INDEX1 94
//#define INDEX2 96

//#define INDEX1 105
//#define INDEX2 106

#if BUILD_LITE!=1

//static lUInt32 calcHash32( const lUInt8 * s, int len )
//{
//    lUInt32 res = 0;
//    for ( int i=0; i<len; i++ ) {
//        // res*31 + s
//        res = (((((((res<<1)+res)<<1)+res)<<1)+res)<<1)+res + s[i];
//    }
//    return res;
//}

// FNV 64bit hash function
// from http://isthe.com/chongo/tech/comp/fnv/#gcc-O3

//#define NO_FNV_GCC_OPTIMIZATION
/*#define FNV_64_PRIME ((lUInt64)0x100000001b3ULL)
static lUInt64 calcHash64( const lUInt8 * s, int len )
{
    const lUInt8 * endp = s + len;
    // 64 bit FNV hash function
    lUInt64 hval = 14695981039346656037ULL;
    for ( ; s<endp; s++ ) {
#if defined(NO_FNV_GCC_OPTIMIZATION)
        hval *= FNV_64_PRIME;
#else *//* NO_FNV_GCC_OPTIMIZATION *//*
        hval += (hval << 1) + (hval << 4) + (hval << 5) +
            (hval << 7) + (hval << 8) + (hval << 40);
#endif *//* NO_FNV_GCC_OPTIMIZATION *//*
        hval ^= *s;
    }
    return hval;
}*/
static lUInt32 calcHash(const lUInt8 * s, int len)
{
    return XXH32(s, len, 0);
}
lUInt32 calcGlobalSettingsHash(int documentId, bool already_rendered)
{
    lUInt32 hash = FORMATTING_VERSION_ID;
    // if ( fontMan->getKerning() )
    //     hash += 127365;
    hash = hash * 31 + (int)fontMan->GetKerningMode();
    // All enabled strengths preserve fractional layout; only enabling or
    // disabling it changes measurements.
    hash = hash * 31 + (fontMan->GetFractionalGlyphPositioning() != 0);
    hash = hash * 31 + fontMan->GetMonospaceSizeScale();
    hash = hash * 31 + (int)fontMan->GetFallbackFontSizesAdjusted();
    hash = hash * 31 + fontMan->GetFontListHash(documentId);
    // Hinting mode change does not need to trigger a re-render, as since
    // we use FT_LOAD_TARGET_LIGHT, hinting has no effect on the x-axis
    // and should not change glyph advances, so it should not change line
    // layout and paragraphs' heights. We just need to _renderedBlockCache.clear()
    // when hinting mode is changed to reformat paragraphs.
    // hash = hash * 31 + (int)fontMan->GetHintingMode();
    hash = hash * 31 + LVRendGetBaseFontWeight();
    hash = hash * 31 + gRenderDPI;
    // If not yet rendered (initial loading with XML parsing), we can
    // ignore some global flags that have not yet produced any effect,
    // so they can possibly be updated between loading and rendering
    // without trigerring a drop of all the styles and rend methods
    // set up in the XML loading phase. This is mostly only needed
    // for TextLangMan::getHash(), as the lang can be set by frontend
    // code after the loading phase, once the book language is known
    // from its metadata, before the rendering that will use the
    // language set. (We could ignore some of the other settings
    // above if we ever need to reset them in between these phases;
    // just be certain they are really not used in the first phase.)
    if ( already_rendered ) {
        hash = hash * 31 + TextLangMan::getHash();
        hash = hash * 31 + HyphMan::getLeftHyphenMin();
        hash = hash * 31 + HyphMan::getRightHyphenMin();
        hash = hash * 31 + HyphMan::getTrustSoftHyphens();
        hash = hash * 31 + UserHyphDict::getHash();
    }
    /*
    printf("  %d %d %d %d %d %d %d %d %d %d %d %d\n",
        (int)fontMan->GetKerningMode(),
        fontMan->GetFractionalGlyphPositioning(),
        fontMan->GetMonospaceSizeScale(),
        (int)fontMan->GetFallbackFontSizesAdjusted(),
        fontMan->GetFontListHash(documentId),
        LVRendGetBaseFontWeight(),
        gRenderDPI,
        TextLangMan::getHash(),
        HyphMan::getLeftHyphenMin(),
        HyphMan::getRightHyphenMin(),
        HyphMan::getTrustSoftHyphens(),
        UserHyphDict::getHash());
    */
    return hash;
}

#if 0
static void dumpRendMethods( ldomNode * node, lString32 prefix )
{
    lString32 name = prefix;
    if ( node->isText() )
        name << node->getText();
    else
        name << "<" << node->getNodeName() << ">   " << fmt::decimal(node->getRendMethod());
    CRLog::trace( "%s ",LCSTR(name) );
    for ( int i=0; i<node->getChildCount(); i++ ) {
        dumpRendMethods( node->getChildNode(i), prefix + "   ");
    }
}
#endif





#define CACHE_FILE_ITEM_MAGIC 0xC007B00C
struct CacheFileItem
{
    lUInt32 _magic;    // magic number
    lUInt16 _dataType;     // data type
    lUInt16 _dataIndex;    // additional data index, for internal usage for data type
    int _blockIndex;   // sequential number of block
    int _blockFilePos; // start of block
    int _blockSize;    // size of block within file
    int _dataSize;     // used data size inside block (<= block size)
    lUInt64 _dataHash; // additional hash of data
    lUInt64 _packedHash; // additional hash of packed data
    lUInt32 _uncompressedSize;   // size of uncompressed block, if compression is applied, 0 if no compression
    lUInt32 _padding;  // explicite padding (this struct would be implicitely padded from 44 bytes to 48 bytes)
                       // so we can set this padding value to 0 (instead of some random data with implicite padding)
                       // in order to get reproducible (same file checksum) cache files when this gets serialized
    bool validate( int fsize )
    {
        if ( _magic!=CACHE_FILE_ITEM_MAGIC ) {
            CRLog::error("CacheFileItem::validate: block magic doesn't match");
            return false;
        }
        if ( _dataSize>_blockSize || _blockSize<0 || _dataSize<0 || _blockFilePos+_dataSize>fsize || _blockFilePos<CACHE_FILE_SECTOR_SIZE) {
            CRLog::error("CacheFileItem::validate: invalid block size or position");
            return false;
        }
        return true;
    }
    CacheFileItem()
    {
    }
    CacheFileItem( lUInt16 dataType, lUInt16 dataIndex )
    : _magic(CACHE_FILE_ITEM_MAGIC)
    , _dataType(dataType)   // data type
    , _dataIndex(dataIndex) // additional data index, for internal usage for data type
    , _blockIndex(0)        // sequential number of block
    , _blockFilePos(0)      // start of block
    , _blockSize(0)         // size of block within file
    , _dataSize(0)          // used data size inside block (<= block size)
    , _dataHash(0)          // hash of data
    , _packedHash(0) // additional hash of packed data
    , _uncompressedSize(0)  // size of uncompressed block, if compression is applied, 0 if no compression
    , _padding(0)           // (padding)
    {
    }
};


struct SimpleCacheFileHeader
{
    char _magic[CACHE_FILE_MAGIC_SIZE] = { 0 }; // magic
    lUInt32 _dirty;
    lUInt32 _dom_version;
    SimpleCacheFileHeader( lUInt32 dirtyFlag, lUInt32 domVersion ) {
        memcpy( _magic, _compressCachedData ? COMPRESSED_CACHE_FILE_MAGIC : UNCOMPRESSED_CACHE_FILE_MAGIC, CACHE_FILE_MAGIC_SIZE );
        _dirty = dirtyFlag;
        _dom_version = domVersion;
    }
};

struct CacheFileHeader : public SimpleCacheFileHeader
{
    lUInt32 _fsize;
    // Padding to explicitly align the index block structure, and that can be
    // be initialized to zero for reproducible file contents.
    lUInt32 _padding;
    CacheFileItem _indexBlock; // index array block parameters,
    // duplicate of one of index records which contains
    bool validate(lUInt32 domVersionRequested)
    {
        if (memcmp(_magic, _compressCachedData ? COMPRESSED_CACHE_FILE_MAGIC : UNCOMPRESSED_CACHE_FILE_MAGIC, CACHE_FILE_MAGIC_SIZE) != 0) {
            CRLog::error("CacheFileHeader::validate: magic doesn't match");
            return false;
        }
        if ( _dirty!=0 ) {
            CRLog::error("CacheFileHeader::validate: dirty flag is set");
            printf("CRE: ignoring cache file (marked as dirty)\n");
            return false;
        }
        if ( _dom_version != domVersionRequested ) {
            CRLog::error("CacheFileHeader::validate: DOM version mismatch");
            printf("CRE: ignoring cache file (dom version mismatch)\n");
            return false;
        }
        return true;
    }
    CacheFileHeader( CacheFileItem * indexRec, int fsize, lUInt32 dirtyFlag, lUInt32 domVersion )
    : SimpleCacheFileHeader(dirtyFlag, domVersion), _padding(0), _indexBlock(0,0)
    {
        if ( indexRec ) {
            memcpy((void*)&_indexBlock, indexRec, sizeof(CacheFileItem));
        } else
            memset((void*)&_indexBlock, 0, sizeof(CacheFileItem));
        _fsize = fsize;
    }
};

/**
 * Cache file implementation.
 */
#if (USE_ZSTD == 1)
typedef struct {
    void* buffOut;
    size_t buffOutSize;
    ZSTD_CCtx* cctx;
} zstd_comp_ress_t;

typedef struct {
    void* buffOut;
    size_t buffOutSize;
    ZSTD_DCtx* dctx;
} zstd_decomp_ress_t;
#endif

class CacheFile
{
    int _sectorSize; // block position and size granularity
    int _size;
    bool _indexChanged;
    bool _dirty;
    lUInt32 _domVersion;
    lString32 _cachePath;
    LVStreamRef _stream; // file stream
    LVPtrVector<CacheFileItem, true> _index; // full file block index
    LVPtrVector<CacheFileItem, false> _freeIndex; // free file block index
    LVHashTable<lUInt32, CacheFileItem*> _map; // hash map for fast search
#if (USE_ZSTD == 1)
    zstd_comp_ress_t* _comp_ress;
    zstd_decomp_ress_t* _decomp_ress;
#endif
    // searches for existing block
    CacheFileItem * findBlock( lUInt16 type, lUInt16 index );
    // alocates block at index, reuses existing one, if possible
    CacheFileItem * allocBlock( lUInt16 type, lUInt16 index, int size );
    // mark block as free, for later reusing
    void freeBlock( CacheFileItem * block );
    // writes file header
    bool updateHeader();
    // writes index block
    bool writeIndex();
    // reads index from file
    bool readIndex();
    // reads all blocks of index and checks CRCs
    bool validateContents();
public:
    // return current file size
    int getSize() { return _size; }
    // create uninitialized cache file, call open or create to initialize
    CacheFile(lUInt32 domVersion);
    // free resources
    ~CacheFile();
    // try open existing cache file
    bool open( lString32 filename );
    // try open existing cache file from stream
    bool open( LVStreamRef stream );
    // create new cache file
    bool create( lString32 filename );
    // create new cache file in stream
    bool create( LVStreamRef stream );
    /// writes block to file
    bool write( lUInt16 type, lUInt16 dataIndex, const lUInt8 * buf, int size, bool compress );
    /// reads and allocates block in memory
    bool read( lUInt16 type, lUInt16 dataIndex, lUInt8 * &buf, int &size );
    /// reads and validates block
    bool validate( CacheFileItem * block );
    /// writes content of serial buffer
    bool write( lUInt16 type, lUInt16 index, SerialBuf & buf, bool compress );
    /// reads content of serial buffer
    bool read( lUInt16 type, lUInt16 index, SerialBuf & buf );
    /// writes content of serial buffer
    bool write( lUInt16 type, SerialBuf & buf, bool compress )
    {
        return write( type, 0, buf, compress);
    }
    /// reads content of serial buffer
    bool read( lUInt16 type, SerialBuf & buf )
    {
        return read(type, 0, buf);
    }
    /// reads block as a stream
    LVStreamRef readStream(lUInt16 type, lUInt16 index);

#if (USE_ZSTD == 1)
    bool allocCompRess(void);
    bool freeCompRess(void);
    bool allocDecompRess(void);
    bool freeDecompRess(void);
#endif
    /// pack data from buf to dstbuf
    bool ldomPack( const lUInt8 * buf, size_t bufsize, lUInt8 * &dstbuf, lUInt32 & dstsize );
    /// unpack data from compbuf to dstbuf
    bool ldomUnpack( const lUInt8 * compbuf, size_t compsize, lUInt8 * &dstbuf, lUInt32 & dstsize );

    /// sets dirty flag value, returns true if value is changed
    bool setDirtyFlag( bool dirty );
    /// sets DOM version value, returns true if value is changed
    bool setDOMVersion( lUInt32 domVersion );
    // flushes index
    bool flush( bool clearDirtyFlag, CRTimerUtil & maxTime );
    int roundSector( int n )
    {
        return (n + (_sectorSize-1)) & ~(_sectorSize-1);
    }
    void setAutoSyncSize(int sz) {
        _stream->setAutoSyncSize(sz);
    }
    void setCachePath(const lString32 cachePath) {
        _cachePath = cachePath;
    }
    const lString32 getCachePath() {
        return _cachePath;
    }
};


// create uninitialized cache file, call open or create to initialize
CacheFile::CacheFile(lUInt32 domVersion)
: _sectorSize( CACHE_FILE_SECTOR_SIZE ), _size(0), _indexChanged(false), _dirty(true), _domVersion(domVersion), _cachePath(lString32::empty_str), _map(1024)
#if (USE_ZSTD == 1)
    , _comp_ress(nullptr), _decomp_ress(nullptr)
#endif
{
}

// free resources
CacheFile::~CacheFile()
{
    if ( !_stream.isNull() ) {
        // don't flush -- leave file dirty
        //CRTimerUtil infinite;
        //flush( true, infinite );
    }
#if (USE_ZSTD == 1)
    freeCompRess();
    freeDecompRess();
#endif
}

/// sets dirty flag value, returns true if value is changed
bool CacheFile::setDirtyFlag( bool dirty )
{
    if ( _dirty==dirty )
        return false;
    if ( !dirty ) {
        CRLog::info("CacheFile::clearing Dirty flag");
        _stream->Flush(true);
    } else {
        CRLog::info("CacheFile::setting Dirty flag");
    }
    _dirty = dirty;
    SimpleCacheFileHeader hdr(_dirty?1:0, _domVersion);
    _stream->SetPos(0);
    lvsize_t bytesWritten = 0;
    _stream->Write(&hdr, sizeof(hdr), &bytesWritten );
    if ( bytesWritten!=sizeof(hdr) )
        return false;
    _stream->Flush(true);
    //CRLog::trace("setDirtyFlag : hdr is saved with Dirty flag = %d", hdr._dirty);
    return true;
}

bool CacheFile::setDOMVersion( lUInt32 domVersion ) {
    if ( _domVersion == domVersion )
        return false;
    CRLog::info("CacheFile::setting DOM version value");
    _domVersion = domVersion;
    SimpleCacheFileHeader hdr(_dirty?1:0, _domVersion);
    _stream->SetPos(0);
    lvsize_t bytesWritten = 0;
    _stream->Write(&hdr, sizeof(hdr), &bytesWritten );
    if ( bytesWritten!=sizeof(hdr) )
        return false;
    _stream->Flush(true);
    //CRLog::trace("setDOMVersion : hdr is saved with DOM version = %u", hdr._domVersionRequested);
    return true;
}

// flushes index
bool CacheFile::flush( bool clearDirtyFlag, CRTimerUtil & maxTime )
{
    if ( clearDirtyFlag ) {
        //setDirtyFlag(true);
        if ( !writeIndex() )
            return false;
        setDirtyFlag(false);
    } else {
        _stream->Flush(false, maxTime);
        //CRLog::trace("CacheFile->flush() took %d ms ", (int)timer.elapsed());
    }
    return true;
}

// reads all blocks of index and checks CRCs
bool CacheFile::validateContents()
{
    CRLog::info("Started validation of cache file contents");
    LVHashTable<lUInt32, CacheFileItem*>::pair * pair;
    for ( LVHashTable<lUInt32, CacheFileItem*>::iterator p = _map.forwardIterator(); (pair=p.next())!=NULL; ) {
        if ( pair->value->_dataType==CBT_INDEX )
            continue;
        if ( !validate(pair->value) ) {
            CRLog::error("Contents validation is failed for block type=%d index=%d", (int)pair->value->_dataType, pair->value->_dataIndex );
            return false;
        }
    }
    CRLog::info("Finished validation of cache file contents -- successful");
    return true;
}

// reads index from file
bool CacheFile::readIndex()
{
    CacheFileHeader hdr(NULL, _size, 0, 0);
    _stream->SetPos(0);
    lvsize_t bytesRead = 0;
    _stream->Read(&hdr, sizeof(hdr), &bytesRead );
    if ( bytesRead!=sizeof(hdr) )
        return false;
    CRLog::info("Header read: DirtyFlag=%d", hdr._dirty);
    CRLog::info("Header read: DOM level=%u", hdr._dom_version);
    if ( !hdr.validate(_domVersion) )
        return false;
    if ( (int)hdr._fsize > _size + 4096-1 ) {
        CRLog::error("CacheFile::readIndex: file size doesn't match with header");
        return false;
    }
    if ( !hdr._indexBlock._blockFilePos )
        return true; // empty index is ok
    if ( hdr._indexBlock._blockFilePos>=(int)hdr._fsize || hdr._indexBlock._blockFilePos+hdr._indexBlock._blockSize>(int)hdr._fsize+4096-1 ) {
        CRLog::error("CacheFile::readIndex: Wrong index file position specified in header");
        return false;
    }
    if ((int)_stream->SetPos(hdr._indexBlock._blockFilePos)!=hdr._indexBlock._blockFilePos ) {
        CRLog::error("CacheFile::readIndex: cannot move file position to index block");
        return false;
    }
    int count = hdr._indexBlock._dataSize / sizeof(CacheFileItem);
    if ( count<0 || count>100000 ) {
        CRLog::error("CacheFile::readIndex: invalid number of blocks in index");
        return false;
    }
    CacheFileItem * index = new CacheFileItem[count];
    bytesRead = 0;
    lvsize_t  sz = sizeof(CacheFileItem)*count;
    _stream->Read(index, sz, &bytesRead );
    if ( bytesRead!=sz )
        return false;
    // check CRC
    lUInt32 hash = calcHash( (lUInt8*)index, sz );
    if ( hdr._indexBlock._dataHash!=hash ) {
        CRLog::error("CacheFile::readIndex: CRC doesn't match found %08x expected %08x", hash, hdr._indexBlock._dataHash);
        delete[] index;
        return false;
    }
    for ( int i=0; i<count; i++ ) {
        if (index[i]._dataType == CBT_INDEX)
            index[i] = hdr._indexBlock;
        if ( !index[i].validate(_size) ) {
            delete[] index;
            return false;
        }
        CacheFileItem * item = new CacheFileItem();
        memcpy(item, &index[i], sizeof(CacheFileItem));
        _index.add( item );
        lUInt32 key = ((lUInt32)item->_dataType)<<16 | item->_dataIndex;
        if ( key==0 )
            _freeIndex.add( item );
        else
            _map.set( key, item );
    }
    delete[] index;
    CacheFileItem * indexitem = findBlock(CBT_INDEX, 0);
    if ( !indexitem ) {
        CRLog::error("CacheFile::readIndex: index block info doesn't match header");
        return false;
    }
    _dirty = hdr._dirty ? true : false;
    return true;
}

// writes index block
bool CacheFile::writeIndex()
{
    if ( !_indexChanged )
        return true; // no changes: no writes

    if ( _index.length()==0 )
        return updateHeader();

    // create copy of index in memory
    int count = _index.length();
    CacheFileItem * indexItem = findBlock(CBT_INDEX, 0);
    if (!indexItem) {
        int sz = sizeof(CacheFileItem) * (count * 2 + 100);
        allocBlock(CBT_INDEX, 0, sz);
        indexItem = findBlock(CBT_INDEX, 0);
        (void)indexItem; // silences clang warning
        count = _index.length();
    }
    CacheFileItem * index = new CacheFileItem[count]();
    int sz = count * sizeof(CacheFileItem);
    for ( int i = 0; i < count; i++ ) {
        memcpy( &index[i], _index[i], sizeof(CacheFileItem) );
        if (index[i]._dataType == CBT_INDEX) {
            index[i]._dataHash = 0;
            index[i]._packedHash = 0;
            index[i]._dataSize = 0;
        }
    }
    bool res = write(CBT_INDEX, 0, (const lUInt8*)index, sz, false);
    delete[] index;

    indexItem = findBlock(CBT_INDEX, 0);
    if ( !res || !indexItem ) {
        CRLog::error("CacheFile::writeIndex: error while writing index!!!");
        return false;
    }

    updateHeader();
    _indexChanged = false;
    return true;
}

// writes file header
bool CacheFile::updateHeader()
{
    CacheFileItem * indexItem = NULL;
    indexItem = findBlock(CBT_INDEX, 0);
    CacheFileHeader hdr(indexItem, _size, _dirty?1:0, _domVersion);
    _stream->SetPos(0);
    lvsize_t bytesWritten = 0;
    _stream->Write(&hdr, sizeof(hdr), &bytesWritten );
    if ( bytesWritten!=sizeof(hdr) )
        return false;
    //CRLog::trace("updateHeader finished: Dirty flag = %d", hdr._dirty);
    return true;
}

//
void CacheFile::freeBlock( CacheFileItem * block )
{
    lUInt32 key = ((lUInt32)block->_dataType)<<16 | block->_dataIndex;
    _map.remove(key);
    block->_dataIndex = 0;
    block->_dataType = 0;
    block->_dataSize = 0;
    _freeIndex.add( block );
}

/// reads block as a stream
LVStreamRef CacheFile::readStream(lUInt16 type, lUInt16 index)
{
    CacheFileItem * block = findBlock(type, index);
    if (block && block->_dataSize) {
#if 0
        lUInt8 * buf = NULL;
        int size = 0;
        if (read(type, index, buf, size))
            return LVCreateMemoryStream(buf, size);
#else
        return LVStreamRef(new LVStreamFragment(_stream, block->_blockFilePos, block->_dataSize));
#endif
    }
    return LVStreamRef();
}

// searches for existing block
CacheFileItem * CacheFile::findBlock( lUInt16 type, lUInt16 index )
{
    lUInt32 key = ((lUInt32)type)<<16 | index;
    CacheFileItem * existing = _map.get( key );
    return existing;
}

// allocates index record for block, sets its new size
CacheFileItem * CacheFile::allocBlock( lUInt16 type, lUInt16 index, int size )
{
    lUInt32 key = ((lUInt32)type)<<16 | index;
    CacheFileItem * existing = _map.get( key );
    if ( existing ) {
        if ( existing->_blockSize >= size ) {
            if ( existing->_dataSize != size ) {
                existing->_dataSize = size;
                _indexChanged = true;
            }
            return existing;
        }
        // old block has not enough space: free it
        freeBlock( existing );
        existing = NULL;
    }
    // search for existing free block of proper size
    int bestSize = -1;
    //int bestIndex = -1;
    for ( int i=0; i<_freeIndex.length(); i++ ) {
        if ( _freeIndex[i] && (_freeIndex[i]->_blockSize>=size) && (bestSize==-1 || _freeIndex[i]->_blockSize<bestSize) ) {
            bestSize = _freeIndex[i]->_blockSize;
            //bestIndex = -1;
            existing = _freeIndex[i];
        }
    }
    if ( existing ) {
        _freeIndex.remove( existing );
        existing->_dataType = type;
        existing->_dataIndex = index;
        existing->_dataSize = size;
        _map.set( key, existing );
        _indexChanged = true;
        return existing;
    }
    // allocate new block
    CacheFileItem * block = new CacheFileItem( type, index );
    _map.set( key, block );
    block->_blockSize = roundSector(size);
    block->_dataSize = size;
    block->_blockIndex = _index.length();
    _index.add(block);
    block->_blockFilePos = _size;
    _size += block->_blockSize;
    _indexChanged = true;
    // really, file size is not extended
    return block;
}

/// reads and validates block
bool CacheFile::validate( CacheFileItem * block )
{
    lUInt8 * buf = NULL;
    unsigned size = 0;

    if ( (int)_stream->SetPos( block->_blockFilePos )!=block->_blockFilePos ) {
        CRLog::error("CacheFile::validate: Cannot set position for block %d:%d of size %d", block->_dataType, block->_dataIndex, (int)size);
        return false;
    }

    // read block from file
    size = block->_dataSize;
    buf = (lUInt8 *)malloc(size);
    lvsize_t bytesRead = 0;
    _stream->Read(buf, size, &bytesRead );
    if ( bytesRead!=size ) {
        CRLog::error("CacheFile::validate: Cannot read block %d:%d of size %d", block->_dataType, block->_dataIndex, (int)size);
        free(buf);
        return false;
    }

    // check CRC for file block
    lUInt32 packedhash = calcHash( buf, size );
    if ( packedhash!=block->_packedHash ) {
        CRLog::error("CacheFile::validate: packed data CRC doesn't match for block %d:%d of size %d", block->_dataType, block->_dataIndex, (int)size);
        free(buf);
        return false;
    }
    free(buf);
    return true;
}

// reads and allocates block in memory
bool CacheFile::read( lUInt16 type, lUInt16 dataIndex, lUInt8 * &buf, int &size )
{
    buf = NULL;
    size = 0;
    CacheFileItem * block = findBlock( type, dataIndex );
    if ( !block ) {
        CRLog::error("CacheFile::read: Block %d:%d not found in file", type, dataIndex);
        return false;
    }
    if ( (int)_stream->SetPos( block->_blockFilePos )!=block->_blockFilePos )
        return false;

    // read block from file
    size = block->_dataSize;
    buf = (lUInt8 *)malloc(size);
    lvsize_t bytesRead = 0;
    _stream->Read(buf, size, &bytesRead );
    if ( (int)bytesRead!=size ) {
        CRLog::error("CacheFile::read: Cannot read block %d:%d of size %d, bytesRead=%d", type, dataIndex, (int)size, (int)bytesRead);
        free(buf);
        buf = NULL;
        size = 0;
        return false;
    }

    bool compress = block->_uncompressedSize!=0;

    if ( compress ) {
        // block is compressed

        // check crc separately only for compressed data
        lUInt32 packedhash = calcHash( buf, size );
        if ( packedhash!=block->_packedHash ) {
            CRLog::error("CacheFile::read: packed data CRC doesn't match for block %d:%d of size %d", type, dataIndex, (int)size);
            free(buf);
            buf = NULL;
            size = 0;
            return false;
        }

        // uncompress block data
        lUInt8 * uncomp_buf = NULL;
        lUInt32 uncomp_size = 0;
        if ( ldomUnpack(buf, size, uncomp_buf, uncomp_size) && uncomp_size==block->_uncompressedSize ) {
            free( buf );
            buf = uncomp_buf;
            size = uncomp_size;
        } else {
            CRLog::error("CacheFile::read: error while uncompressing data for block %d:%d of size %d", type, dataIndex, (int)size);
            free(buf);
            buf = NULL;
            size = 0;
            return false;
        }
    }

    // check CRC
    lUInt32 hash = calcHash( buf, size );
    if (hash != block->_dataHash) {
        CRLog::error("CacheFile::read: CRC doesn't match for block %d:%d of size %d", type, dataIndex, (int)size);
        free(buf);
        buf = NULL;
        size = 0;
        return false;
    }
    // Success. Don't forget to free allocated block externally
    return true;
}

// writes block to file
bool CacheFile::write( lUInt16 type, lUInt16 dataIndex, const lUInt8 * buf, int size, bool compress )
{
    // check whether data is changed
    lUInt32 newhash = calcHash( buf, size );
    CacheFileItem * existingblock = findBlock( type, dataIndex );

    if (existingblock) {
        bool sameSize = ((int)existingblock->_uncompressedSize==size) || (existingblock->_uncompressedSize==0 && (int)existingblock->_dataSize==size);
        if (sameSize && existingblock->_dataHash == newhash ) {
            return true;
        }
    }

#if 0
    if (existingblock)
        CRLog::trace("*    oldsz=%d oldhash=%08x", (int)existingblock->_uncompressedSize, (int)existingblock->_dataHash);
    CRLog::trace("* wr block t=%d[%d] sz=%d hash=%08x", type, dataIndex, size, newhash);
#endif
    setDirtyFlag(true);

    lUInt32 uncompressedSize = 0;
    lUInt64 newpackedhash = newhash;
    if (!_compressCachedData)
        compress = false;
    if ( compress ) {
        lUInt8 * dstbuf = NULL;
        lUInt32 dstsize = 0;
        if ( !ldomPack( buf, size, dstbuf, dstsize ) ) {
            compress = false;
        } else {
            uncompressedSize = size;
            size = dstsize;
            buf = dstbuf;
            newpackedhash = calcHash( buf, size );
#if DEBUG_DOM_STORAGE==1
            //CRLog::trace("packed block %d:%d : %d to %d bytes (%d%%)", type, dataIndex, srcsize, dstsize, srcsize>0?(100*dstsize/srcsize):0 );
#endif
        }
    }

    CacheFileItem * block = NULL;
    if ( existingblock && existingblock->_dataSize>=size ) {
        // reuse existing block
        block = existingblock;
    } else {
        // allocate new block
        if ( existingblock )
            freeBlock( existingblock );
        block = allocBlock( type, dataIndex, size );
    }
    if ( !block )
    {
#if DOC_DATA_COMPRESSION_LEVEL!=0
        if ( compress ) {
            free( (void*)buf );
        }
#endif
        return false;
    }
    if ( (int)_stream->SetPos( block->_blockFilePos )!=block->_blockFilePos )
    {
#if DOC_DATA_COMPRESSION_LEVEL!=0
        if ( compress ) {
            free( (void*)buf );
        }
#endif
        return false;
    }
    // assert: size == block->_dataSize
    // actual writing of data
    block->_dataSize = size;
    lvsize_t bytesWritten = 0;
    _stream->Write(buf, size, &bytesWritten );
    if ( (int)bytesWritten!=size )
    {
#if DOC_DATA_COMPRESSION_LEVEL!=0
        if ( compress ) {
            free( (void*)buf );
        }
#endif
        return false;
    }
#if CACHE_FILE_WRITE_BLOCK_PADDING==1
    int paddingSize = block->_blockSize - size; //roundSector( size ) - size
    if ( paddingSize ) {
        if ((int)block->_blockFilePos + (int)block->_dataSize >= (int)_stream->GetSize() - _sectorSize) {
            LASSERT(size + paddingSize == block->_blockSize );
//            if (paddingSize > 16384) {
//                CRLog::error("paddingSize > 16384");
//            }
//            LASSERT(paddingSize <= 16384);
            lUInt8 tmp[16384];//paddingSize];
            memset(tmp, 0xFF, paddingSize < 16384 ? paddingSize : 16384);
            do {
                int blkSize = paddingSize < 16384 ? paddingSize : 16384;
                _stream->Write(tmp, blkSize, &bytesWritten );
                paddingSize -= blkSize;
            } while (paddingSize > 0);
        }
    }
#endif
    //_stream->Flush(true);
    // update CRC
    block->_dataHash = newhash;
    block->_packedHash = newpackedhash;
    block->_uncompressedSize = uncompressedSize;

    if ( compress ) {
        free( (void*)buf );
    }
    _indexChanged = true;

    //CRLog::error("CacheFile::write: block %d:%d (pos %ds, size %ds) is written (crc=%08x)", type, dataIndex, (int)block->_blockFilePos/_sectorSize, (int)(size+_sectorSize-1)/_sectorSize, block->_dataCRC);
    // success
    return true;
}

/// writes content of serial buffer
bool CacheFile::write( lUInt16 type, lUInt16 index, SerialBuf & buf, bool compress )
{
    return write( type, index, buf.buf(), buf.pos(), compress );
}

/// reads content of serial buffer
bool CacheFile::read( lUInt16 type, lUInt16 index, SerialBuf & buf )
{
    lUInt8 * tmp = NULL;
    int size = 0;
    bool res = read( type, index, tmp, size );
    if ( res ) {
        buf.set( tmp, size );
    }
    buf.setPos(0);
    return res;
}

// try open existing cache file
bool CacheFile::open( lString32 filename )
{
    LVStreamRef stream = LVOpenFileStream( filename.c_str(), LVOM_APPEND );
    if ( !stream ) {
        CRLog::error( "CacheFile::open: cannot open file %s", LCSTR(filename));
        return false;
    }
    crSetFileToRemoveOnFatalError(LCSTR(filename));
    return open(stream);
}


// try open existing cache file
bool CacheFile::open( LVStreamRef stream )
{
    _stream = stream;
    _size = _stream->GetSize();
    //_stream->setAutoSyncSize(STREAM_AUTO_SYNC_SIZE);

    if ( !readIndex() ) {
        CRLog::error("CacheFile::open : cannot read index from file");
        printf("CRE: failed reading index from cache file\n");
        return false;
    }
    if (_enableCacheFileContentsValidation && !validateContents() ) {
        CRLog::error("CacheFile::open : file contents validation failed");
        printf("CRE: failed validating cache file contents\n");
        return false;
    }
    return true;
}

bool CacheFile::create( lString32 filename )
{
    LVStreamRef stream = LVOpenFileStream( filename.c_str(), LVOM_APPEND );
    if ( _stream.isNull() ) {
        CRLog::error( "CacheFile::create: cannot create file %s", LCSTR(filename));
        return false;
    }
    crSetFileToRemoveOnFatalError(LCSTR(filename));
    return create(stream);
}

bool CacheFile::create( LVStreamRef stream )
{
    _stream = stream;
    //_stream->setAutoSyncSize(STREAM_AUTO_SYNC_SIZE);
    if ( _stream->SetPos(0)!=0 ) {
        CRLog::error( "CacheFile::create: cannot seek file");
        _stream.Clear();
        return false;
    }

    _size = _sectorSize;
    LVArray<lUInt8> sector0(_sectorSize, 0);
    lvsize_t bytesWritten = 0;
    _stream->Write(sector0.get(), _sectorSize, &bytesWritten );
    if ( (int)bytesWritten!=_sectorSize ) {
        _stream.Clear();
        return false;
    }
    if (!updateHeader()) {
        _stream.Clear();
        return false;
    }
    return true;
}

#if (USE_ZSTD == 1)
bool CacheFile::allocCompRess(void)
{
    // printf("CacheFile::allocCompRess\n");
    _comp_ress = new zstd_comp_ress_t;
    _comp_ress->buffOut = nullptr;
    _comp_ress->cctx = nullptr;

    _comp_ress->buffOutSize = ZSTD_CStreamOutSize();
    _comp_ress->buffOut = malloc(_comp_ress->buffOutSize);
    if (!_comp_ress->buffOut) {
        return false;
    }
    _comp_ress->cctx = ZSTD_createCCtx();
    if (_comp_ress->cctx == nullptr) {
        return false;
    }

    // Parameters are sticky
    // NOTE: ZSTD_CLEVEL_DEFAULT is currently 3, sane range is 1-19
    ZSTD_CCtx_setParameter(_comp_ress->cctx, ZSTD_c_compressionLevel, ZSTD_CLEVEL_DEFAULT);
    // This would be redundant with CRe's own calcHash, AFAICT?
    //ZSTD_CCtx_setParameter(_comp_ress->cctx, ZSTD_c_checksumFlag, 1);

    // Threading? (Requires libzstd built w/ threading support)
    // NOTE: Since we always use ZSTD_e_end, which basically defers to ZSTD_compress2(), this will *not* make it async,
    //       it'll still block.
    //ZSTD_CCtx_setParameter(_comp_ress->cctx, ZSTD_c_nbWorkers, 4);

    return true;
}

bool CacheFile::freeCompRess(void)
{
    // printf("CacheFile::freeCompRess\n");
    if (_comp_ress) {
        ZSTD_freeCCtx(_comp_ress->cctx);
        _comp_ress->cctx = nullptr;
        free(_comp_ress->buffOut);
        _comp_ress->buffOut = nullptr;
        delete _comp_ress;
        _comp_ress = nullptr;

        return true;
    }

    return false;
}

/// pack data from buf to dstbuf
bool CacheFile::ldomPack( const lUInt8 * buf, size_t bufsize, lUInt8 * &dstbuf, lUInt32 & dstsize )
{
    // printf("ldomPack() <- %p (%zu)\n", buf, bufsize);

    // Lazy init our ressources, and keep 'em around
    if (!_comp_ress) {
        if(!allocCompRess()) {
            CRLog::error("ldomPack() failed to allocate ressources");
            return false;
        }
    }

    // c.f., ZSTD's examples/streaming_compression.c
    // NOTE: We could probably gain much by training zstd and using a dictionary, here ;).
    size_t const buffOutSize = _comp_ress->buffOutSize;
    void*  const buffOut = _comp_ress->buffOut;
    ZSTD_CCtx* const cctx = _comp_ress->cctx;

    // Reset the context
    size_t const err = ZSTD_CCtx_reset(cctx, ZSTD_reset_session_only);
    if (ZSTD_isError(err)) {
        CRLog::error("ZSTD_CCtx_reset() error: %s", ZSTD_getErrorName(err));
        return false;
    }

    // Tell the compressor just how much data we need to compress
    ZSTD_CCtx_setPledgedSrcSize(cctx, bufsize);

    // Debug: compare current buffOutSize against the worst-case
    // printf("ZSTD_compressBound(): %zu\n", ZSTD_compressBound(bufsize));

    size_t compressed_size = 0;
    lUInt8 *compressed_buf = NULL;

    ZSTD_EndDirective const mode = ZSTD_e_end;
    ZSTD_inBuffer input = { buf, bufsize, 0 };
    int finished = 0;
    do {
        ZSTD_outBuffer output = { buffOut, buffOutSize, 0 };
        size_t const remaining = ZSTD_compressStream2(cctx, &output, &input, mode);
        if (ZSTD_isError(remaining)) {
            CRLog::error("ZSTD_compressStream2() error: %s (%zu -> %zu)", ZSTD_getErrorName(remaining), bufsize, compressed_size);
            if (compressed_buf) {
                free(compressed_buf);
            }
            return false;
        }

        compressed_buf = cr_realloc(compressed_buf, compressed_size + output.pos);
        memcpy(compressed_buf + compressed_size, buffOut, output.pos);
        compressed_size += output.pos;

        finished = (remaining == 0);
        // printf("ldomPack(): finished? %d (current chunk: %zu/%zu; total in: %zu; total out: %zu)\n", finished, output.pos, output.size, bufsize, compressed_size);
    } while (!finished);

    dstsize = compressed_size;
    dstbuf = compressed_buf;
    // printf("ldomPack() done: %zu -> %zu\n", bufsize, compressed_size);
    return true;
}

bool CacheFile::allocDecompRess(void)
{
    // printf("CacheFile::allocDecompRess\n");
    _decomp_ress = new zstd_decomp_ress_t;
    _decomp_ress->buffOut = nullptr;
    _decomp_ress->dctx = nullptr;

    _decomp_ress->buffOutSize = ZSTD_DStreamOutSize();
    _decomp_ress->buffOut = malloc(_decomp_ress->buffOutSize);
    if (!_decomp_ress->buffOut) {
        return false;
    }
    _decomp_ress->dctx = ZSTD_createDCtx();
    if (_decomp_ress->dctx == nullptr) {
        return false;
    }

    return true;
}

bool CacheFile::freeDecompRess(void)
{
    // printf("CacheFile::freeDecompRess\n");
    if (_decomp_ress) {
        ZSTD_freeDCtx(_decomp_ress->dctx);
        _decomp_ress->dctx = nullptr;
        free(_decomp_ress->buffOut);
        _decomp_ress->buffOut = nullptr;
        delete _decomp_ress;
        _decomp_ress = nullptr;

        return true;
    }

    return false;
}

/// unpack data from compbuf to dstbuf
bool CacheFile::ldomUnpack( const lUInt8 * compbuf, size_t compsize, lUInt8 * &dstbuf, lUInt32 & dstsize  )
{
    // printf("ldomUnpack() <- %p (%zu)\n", compbuf, compsize);

    // Lazy init our ressources, and keep 'em around
    if (!_decomp_ress) {
        if(!allocDecompRess()) {
            CRLog::error("ldomUnpack() failed to allocate ressources");
            return false;
        }
    }

    // c.f., ZSTD's examples/streaming_decompression.c
    size_t const buffOutSize = _decomp_ress->buffOutSize;
    void*  const buffOut = _decomp_ress->buffOut;
    ZSTD_DCtx* const dctx = _decomp_ress->dctx;

    // Reset the context
    size_t const err = ZSTD_DCtx_reset(dctx, ZSTD_reset_session_only);
    if (ZSTD_isError(err)) {
        CRLog::error("ZSTD_DCtx_reset() error: %s", ZSTD_getErrorName(err));
        return false;
    }

    size_t uncompressed_size = 0;
    lUInt8 *uncompressed_buf = NULL;

    size_t lastRet = 0;
    ZSTD_inBuffer input = { compbuf, compsize, 0 };
    while (input.pos < input.size) {
        ZSTD_outBuffer output = { buffOut, buffOutSize, 0 };
        size_t const ret = ZSTD_decompressStream(dctx, &output , &input);
        if (ZSTD_isError(ret)) {
            CRLog::error("ZSTD_decompressStream() error: %s (%zu -> %zu)", ZSTD_getErrorName(ret), compsize, uncompressed_size);
            if (uncompressed_buf) {
                free(uncompressed_buf);
            }
            return false;
        }

        uncompressed_buf = cr_realloc(uncompressed_buf, uncompressed_size + output.pos);
        memcpy(uncompressed_buf + uncompressed_size, buffOut, output.pos);
        uncompressed_size += output.pos;

        lastRet = ret;
        // printf("ldomUnpack(): ret: %zu (current chunk: %zu/%zu)\n", ret, output.pos, output.size);
    }

    if (lastRet != 0) {
        CRLog::error("ldomUnpack(): EOF before end of stream: %zu", lastRet);
        if (uncompressed_buf) {
            free(uncompressed_buf);
        }
        return false;
    }

    dstsize = uncompressed_size;
    dstbuf = uncompressed_buf;
    // printf("ldomUnpack() done: %zu -> %zu\n", compsize, uncompressed_size);
    return true;
}
#else
/// pack data from buf to dstbuf
bool CacheFile::ldomPack( const lUInt8 * buf, size_t bufsize, lUInt8 * &dstbuf, lUInt32 & dstsize )
{
    lUInt8 tmp[PACK_BUF_SIZE]; // 64K buffer for compressed data
    int ret;
    z_stream z;
    z.zalloc = Z_NULL;
    z.zfree = Z_NULL;
    z.opaque = Z_NULL;
    ret = deflateInit( &z, DOC_DATA_COMPRESSION_LEVEL );
    if ( ret != Z_OK )
        return false;
    z.avail_in = bufsize;
    z.next_in = (unsigned char *)buf;
    int compressed_size = 0;
    lUInt8 *compressed_buf = NULL;
    while (true) {
        z.avail_out = PACK_BUF_SIZE;
        z.next_out = tmp;
        ret = deflate( &z, Z_FINISH );
        if (ret == Z_STREAM_ERROR) { // some error occured while packing
            deflateEnd(&z);
            if (compressed_buf)
                free(compressed_buf);
            // printf("deflate() error: %d (%d > %d)\n", ret, bufsize, compressed_size);
            return false;
        }
        int have = PACK_BUF_SIZE - z.avail_out;
        compressed_buf = cr_realloc(compressed_buf, compressed_size + have);
        memcpy(compressed_buf + compressed_size, tmp, have ); // cppcheck-suppress uninitvar
        compressed_size += have;
        if (z.avail_out != 0) // buffer not fully filled = deflate is done
            break;
        // printf("deflate() additional call needed (%d > %d)\n", bufsize, compressed_size);
    }
    deflateEnd(&z);
    dstsize = compressed_size;
    dstbuf = compressed_buf;
    // printf("deflate() done: %d > %d\n", bufsize, compressed_size);
    return true;
}

/// unpack data from compbuf to dstbuf
bool CacheFile::ldomUnpack( const lUInt8 * compbuf, size_t compsize, lUInt8 * &dstbuf, lUInt32 & dstsize  )
{
    lUInt8 tmp[UNPACK_BUF_SIZE]; // 256K buffer for uncompressed data
    int ret;
    z_stream z = { 0 };
    z.zalloc = Z_NULL;
    z.zfree = Z_NULL;
    z.opaque = Z_NULL;
    ret = inflateInit( &z );
    if ( ret != Z_OK )
        return false;
    z.avail_in = compsize;
    z.next_in = (unsigned char *)compbuf;
    lUInt32 uncompressed_size = 0;
    lUInt8 *uncompressed_buf = NULL;
    while (true) {
        z.avail_out = UNPACK_BUF_SIZE;
        z.next_out = tmp;
        ret = inflate( &z, Z_SYNC_FLUSH );
        if (ret != Z_OK && ret != Z_STREAM_END) { // some error occured while unpacking
            inflateEnd(&z);
            if (uncompressed_buf)
                free(uncompressed_buf);
            // printf("inflate() error: %d (%d > %d)\n", ret, compsize, uncompressed_size);
            return false;
        }
        lUInt32 have = UNPACK_BUF_SIZE - z.avail_out;
        uncompressed_buf = cr_realloc(uncompressed_buf, uncompressed_size + have);
        memcpy(uncompressed_buf + uncompressed_size, tmp, have ); // cppcheck-suppress uninitvar
        uncompressed_size += have;
        if (ret == Z_STREAM_END) {
            break;
        }
        // printf("inflate() additional call needed (%d > %d)\n", compsize, uncompressed_size);
    }
    inflateEnd(&z);
    dstsize = uncompressed_size;
    dstbuf = uncompressed_buf;
    // printf("inflate() done %d > %d\n", compsize, uncompressed_size);
    return true;
}
#endif

// BLOB storage

class ldomBlobItem {
    int _storageIndex;
    lString32 _name;
    int _size;
    lUInt8 * _data;
public:
    ldomBlobItem( lString32 name ) : _storageIndex(-1), _name(name), _size(0), _data(NULL) {

    }
    ~ldomBlobItem() {
        if ( _data )
            delete[] _data; // NOLINT(clang-analyzer-cplusplus.NewDelete)
    }
    int getSize() { return _size; }
    int getIndex() { return _storageIndex; }
    lUInt8 * getData() { return _data; }
    lString32 getName() { return _name; }
    void setIndex(int index, int size) {
        if ( _data )
            delete[] _data;
        _data = NULL;
        _storageIndex = index;
        _size = size;
    }
    void setData( const lUInt8 * data, int size ) {
        if ( _data )
            delete[] _data;
        if (data && size>0) {
            _data = new lUInt8[size];
            memcpy(_data, data, size);
            _size = size;
        } else {
            _data = NULL;
            _size = -1;
        }
    }
};

ldomBlobCache::ldomBlobCache() : _cacheFile(NULL), _changed(false)
{

}

#define BLOB_INDEX_MAGIC "BLOBINDX"

bool ldomBlobCache::loadIndex()
{
    bool res;
    SerialBuf buf(0, true);
    res = _cacheFile->read(CBT_BLOB_INDEX, buf);
    if (!res) {
        _list.clear();
        return true; // missing blob index: treat as empty list of blobs
    }
    if (!buf.checkMagic(BLOB_INDEX_MAGIC)) {
        return false;
    }
    lUInt32 len;
    buf >> len;
    for ( lUInt32 i = 0; i<len; i++ ) {
        lString32 name;
        buf >> name;
        lUInt32 size;
        buf >> size;
        if (buf.error())
            break;
        ldomBlobItem * item = new ldomBlobItem(name);
        item->setIndex(i, size);
        _list.add(item);
    }
    res = !buf.error();
    return res;
}

bool ldomBlobCache::saveIndex()
{
    bool res;
    SerialBuf buf(0, true);
    buf.putMagic(BLOB_INDEX_MAGIC);
    lUInt32 len = _list.length();
    buf << len;
    for ( lUInt32 i = 0; i<len; i++ ) {
        ldomBlobItem * item = _list[i];
        buf << item->getName();
        buf << (lUInt32)item->getSize();
    }
    res = _cacheFile->write( CBT_BLOB_INDEX, buf, false );
    return res;
}

ContinuousOperationResult ldomBlobCache::saveToCache(CRTimerUtil & timeout)
{
    if (!_list.length() || !_changed || _cacheFile==NULL) {
        return CR_DONE;
    }
    bool res = true;
    for ( int i=0; i<_list.length(); i++ ) {
        ldomBlobItem * item = _list[i];
        if ( item->getData() ) {
            res = _cacheFile->write(CBT_BLOB_DATA, i, item->getData(), item->getSize(), false) && res;
            if (res)
                item->setIndex(i, item->getSize());
        }
        if (timeout.expired()) {
            return CR_TIMEOUT;
        }
    }
    res = saveIndex() && res;
    if ( res ) {
        _changed = false;
    }
    return res ? CR_DONE : CR_ERROR;
}

void ldomBlobCache::setCacheFile( CacheFile * cacheFile )
{
    _cacheFile = cacheFile;
    CRTimerUtil infinite;
    if (_list.empty())
        loadIndex();
    else
        saveToCache(infinite);
}

bool ldomBlobCache::addBlob( const lUInt8 * data, int size, lString32 name )
{
    CRLog::debug("ldomBlobCache::addBlob( %s, size=%d, [%02x,%02x,%02x,%02x] )", LCSTR(name), size, data[0], data[1], data[2], data[3]);
    int index = _list.length();
    ldomBlobItem * item = new ldomBlobItem(name);
    if (_cacheFile != NULL) {
        _cacheFile->write(CBT_BLOB_DATA, index, data, size, false);
        item->setIndex(index, size);
    } else {
        item->setData(data, size);
    }
    _list.add(item);
    _changed = true;
    return true;
}

LVStreamRef ldomBlobCache::getBlob( lString32 name )
{
    ldomBlobItem * item = NULL;
    lUInt16 index = 0;
    for ( int i=0; i<_list.length(); i++ ) {
        if (_list[i]->getName() == name) {
            item = _list[i];
            index = i;
            break;
        }
    }
    if (item) {
        if (item->getData()) {
            // RAM
            return LVCreateMemoryStream(item->getData(), item->getSize(), true);
        } else {
            // CACHE FILE
            return _cacheFile->readStream(CBT_BLOB_DATA, index);
        }
    }
    return LVStreamRef();
}

//#define DEBUG_RENDER_RECT_ACCESS
#ifdef DEBUG_RENDER_RECT_ACCESS
  static signed char render_rect_flags[200000]={0};
  static void rr_lock( ldomNode * node )
  {
    int index = node->getDataIndex()>>4;
    CRLog::debug("RenderRectAccessor(%d) lock", index );
    if ( render_rect_flags[index] )
        crFatalError(123, "render rect accessor: cannot get lock");
    render_rect_flags[index] = 1;
  }
  static void rr_unlock( ldomNode * node )
  {
    int index = node->getDataIndex()>>4;
    CRLog::debug("RenderRectAccessor(%d) lock", index );
    if ( !render_rect_flags[index] )
        crFatalError(123, "render rect accessor: unlock w/o lock");
    render_rect_flags[index] = 0;
  }
#endif

RenderRectAccessor::RenderRectAccessor( ldomNode * node )
: _node(node), _modified(false), _dirty(false)
{
#ifdef DEBUG_RENDER_RECT_ACCESS
    rr_lock( _node );
#endif
    _node->getRenderData(*this);
}

RenderRectAccessor::~RenderRectAccessor()
{
    if ( _modified )
        _node->setRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
    if ( !_dirty )
        rr_unlock( _node );
#endif
}

void RenderRectAccessor::clear()
{
    lvdomElementFormatRec::clear(); // will clear every field
    _modified = true;
    _dirty = false;
}

void RenderRectAccessor::push()
{
    if ( _modified ) {
        _node->setRenderData(*this);
        _modified = false;
        _dirty = true;
        #ifdef DEBUG_RENDER_RECT_ACCESS
            rr_unlock( _node );
        #endif
    }
}

void RenderRectAccessor::setX( int x )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _x != x ) {
        _x = x;
        _modified = true;
    }
}
void RenderRectAccessor::setY( int y )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _y != y ) {
        _y = y;
        _modified = true;
    }
}
void RenderRectAccessor::setWidth( int w )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _width != w ) {
        _width = w;
        _modified = true;
    }
}
void RenderRectAccessor::setHeight( int h )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _height != h ) {
        _height = h;
        _modified = true;
    }
}

int RenderRectAccessor::getX()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _x;
}
int RenderRectAccessor::getY()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _y;
}
int RenderRectAccessor::getWidth()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _width;
}
int RenderRectAccessor::getHeight()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _height;
}
void RenderRectAccessor::getRect( lvRect & rc )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    rc.left = _x;
    rc.top = _y;
    rc.right = _x + _width;
    rc.bottom = _y + _height;
}

void RenderRectAccessor::setInnerX( int x )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _inner_x != x ) {
        _inner_x = x;
        _modified = true;
    }
}
void RenderRectAccessor::setInnerY( int y )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _inner_y != y ) {
        _inner_y = y;
        _modified = true;
    }
}
void RenderRectAccessor::setInnerWidth( int w )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _inner_width != w ) {
        _inner_width = w;
        _modified = true;
    }
}
int RenderRectAccessor::getInnerX()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _inner_x;
}
int RenderRectAccessor::getInnerY()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _inner_y;
}
int RenderRectAccessor::getInnerWidth()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _inner_width;
}
int RenderRectAccessor::getUsableLeftOverflow()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _usable_left_overflow;
}
int RenderRectAccessor::getUsableRightOverflow()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _usable_right_overflow;
}
void RenderRectAccessor::setUsableLeftOverflow( int dx )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( dx < 0 ) dx = 0; // don't allow a negative value
    if ( _usable_left_overflow != dx ) {
        _usable_left_overflow = dx;
        _modified = true;
    }
}
void RenderRectAccessor::setUsableRightOverflow( int dx )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( dx < 0 ) dx = 0; // don't allow a negative value
    if ( _usable_right_overflow != dx ) {
        _usable_right_overflow = dx;
        _modified = true;
    }
}
int RenderRectAccessor::getTopOverflow()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _top_overflow;
}
int RenderRectAccessor::getBottomOverflow()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _bottom_overflow;
}
void RenderRectAccessor::setTopOverflow( int dy )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( dy < 0 ) dy = 0; // don't allow a negative value
    if ( _top_overflow != dy ) {
        _top_overflow = dy;
        _modified = true;
    }
}
void RenderRectAccessor::setBottomOverflow( int dy )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( dy < 0 ) dy = 0; // don't allow a negative value
    if ( _bottom_overflow != dy ) {
        _bottom_overflow = dy;
        _modified = true;
    }
}
int RenderRectAccessor::getBaseline()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _baseline;
}
void RenderRectAccessor::setBaseline( int baseline )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _baseline != baseline ) {
        _baseline = baseline;
        _modified = true;
    }
}
int RenderRectAccessor::getListPropNodeIndex()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _listprop_node_idx;
}
void RenderRectAccessor::setListPropNodeIndex( int idx )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _listprop_node_idx != idx ) {
        _listprop_node_idx = idx;
        _modified = true;
    }
}
int RenderRectAccessor::getLangNodeIndex()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _lang_node_idx;
}

int RenderRectAccessor::getPercentHeightBase()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _percent_height_base;
}

void RenderRectAccessor::setPercentHeightBase( int height )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _percent_height_base != height ) {
        _percent_height_base = height;
        _modified = true;
    }
}
void RenderRectAccessor::setLangNodeIndex( int idx )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _lang_node_idx != idx ) {
        _lang_node_idx = idx;
        _modified = true;
    }
}
unsigned short RenderRectAccessor::getFlags()
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    return _flags;
}
void RenderRectAccessor::setFlags( unsigned short flags )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _flags != flags ) {
        _flags = flags;
        _modified = true;
    }
}
void RenderRectAccessor::getTopRectsExcluded( int & lw, int & lh, int & rw, int & rh )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    lw = _extra1 >> 16;    // Both stored in a single int slot (widths are
    rw = _extra1 & 0xFFFF; // constrained to lUint16 in many other places)
    lh = _extra2;
    rh = _extra3;
}
void RenderRectAccessor::setTopRectsExcluded( int lw, int lh, int rw, int rh )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _extra2 != lh || _extra3 != rh || (_extra1>>16) != lw || (_extra1&0xFFFF) != rw ) {
        _extra1 = (lw<<16) + rw;
        _extra2 = lh;
        _extra3 = rh;
        _modified = true;
    }
}
void RenderRectAccessor::getNextFloatMinYs( int & left, int & right )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    left = _extra4;
    right = _extra5;
}
void RenderRectAccessor::setNextFloatMinYs( int left, int right )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    if ( _extra4 != left || _extra5 != right ) {
        _extra4 = left;
        _extra5 = right;
        _modified = true;
    }
}
void RenderRectAccessor::getInvolvedFloatIds( int & float_count, lUInt32 * float_ids )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    float_count = _extra0;
    if (float_count > 0) float_ids[0] = _extra1;
    if (float_count > 1) float_ids[1] = _extra2;
    if (float_count > 2) float_ids[2] = _extra3;
    if (float_count > 3) float_ids[3] = _extra4;
    if (float_count > 4) float_ids[4] = _extra5;
}
void RenderRectAccessor::setInvolvedFloatIds( int float_count, const lUInt32 * float_ids )
{
    if ( _dirty ) {
        _dirty = false;
        _node->getRenderData(*this);
#ifdef DEBUG_RENDER_RECT_ACCESS
        rr_lock( _node );
#endif
    }
    _extra0 = float_count;
    if (float_count > 0) _extra1 = float_ids[0];
    if (float_count > 1) _extra2 = float_ids[1];
    if (float_count > 2) _extra3 = float_ids[2];
    if (float_count > 3) _extra4 = float_ids[3];
    if (float_count > 4) _extra5 = float_ids[4];
    _modified = true;
}


class ldomPersistentText;
class ldomPersistentElement;

/// common header for data storage items
struct DataStorageItemHeader {
    /// item type: LXML_TEXT_NODE, LXML_ELEMENT_NODE, LXML_NO_DATA
    lUInt16 type;
    /// size of item / 16
    lUInt16 sizeDiv16;
    /// data index of this node in document
    lInt32 dataIndex;
    /// data index of parent node in document, 0 means no parent
    lInt32 parentIndex;
};

/// text node storage implementation
struct TextDataStorageItem : public DataStorageItemHeader {
    /// utf8 text length, characters
    lUInt16 length;
    /// utf8 text, w/o zero
    lChar8 text[2]; // utf8 text follows here, w/o zero byte at end
    /// return text
    inline lString32 getText() { return Utf8ToUnicode( text, length ); }
    inline lString8 getText8() { return lString8( text, length ); }
};

/// element node data storage
struct ElementDataStorageItem : public DataStorageItemHeader {
    lUInt16 id;
    lUInt16 nsid;
    lInt16  attrCount;
    lUInt8  rendMethod;
    lUInt8  reserved8;
    lInt32  childCount;
    lInt32  children[1];
    lUInt16 * attrs() { return (lUInt16 *)(children + childCount); }
    lxmlAttribute * attr( int index ) { return (lxmlAttribute *)&(((lUInt16 *)(children + childCount))[index*4]); }
    lUInt32 getAttrValueId( lUInt16 ns, lUInt16 id )
    {
        lUInt16 * a = attrs();
        for ( int i=0; i<attrCount; i++ ) {
            lxmlAttribute * attr = (lxmlAttribute *)(&a[i*4]);
            if ( !attr->compare( ns, id ) )
                continue;
            return  attr->index;
        }
        return LXML_ATTR_VALUE_NONE;
    }
    lxmlAttribute * findAttr( lUInt16 ns, lUInt16 id )
    {
        lUInt16 * a = attrs();
        for ( int i=0; i<attrCount; i++ ) {
            lxmlAttribute * attr = (lxmlAttribute *)(&a[i*4]);
            if ( attr->compare( ns, id ) )
                return attr;
        }
        return NULL;
    }
    // TODO: add items here
    //css_style_ref_t _style;
    //font_ref_t      _font;
};

#endif


//=================================================================
// tinyNodeCollection implementation
//=================================================================

tinyNodeCollection::tinyNodeCollection()
: _textCount(0)
, _textNextFree(0)
, _elemCount(0)
, _elemNextFree(0)
, _styles(STYLE_HASH_TABLE_SIZE)
, _fonts(FONT_HASH_TABLE_SIZE)
, _tinyElementCount(0)
, _itemCount(0)
#if BUILD_LITE!=1
, _renderedBlockCache( 256 )
, _cacheFile(NULL)
, _cacheFileStale(true)
, _cacheFileLeaveAsDirty(false)
, _mapped(false)
, _maperror(false)
, _mapSavingStage(0)
, _spaceWidthScalePercent(DEF_SPACE_WIDTH_SCALE_PERCENT)
, _minSpaceCondensingPercent(DEF_MIN_SPACE_CONDENSING_PERCENT)
, _unusedSpaceThresholdPercent(DEF_UNUSED_SPACE_THRESHOLD_PERCENT)
, _maxAddedLetterSpacingPercent(DEF_MAX_ADDED_LETTER_SPACING_PERCENT)
, _cjkWidthScalePercent(DEF_CJK_WIDTH_SCALE_PERCENT)
, _nodeStyleHash(0)
, _nodeDisplayStyleHash(NODE_DISPLAY_STYLE_HASH_UNINITIALIZED)
, _nodeDisplayStyleHashInitial(NODE_DISPLAY_STYLE_HASH_UNINITIALIZED)
, _nodeStylesInvalidIfLoadingReasons(0)
, _boxingWishedButPreventedByCache(false)
#endif
, _hangingPunctuationEnabled(false)
, _renderBlockRenderingFlags(DEF_RENDER_BLOCK_RENDERING_FLAGS)
, _DOMVersionRequested(DOM_VERSION_CURRENT)
, _interlineScaleFactor(INTERLINE_SCALE_FACTOR_NO_SCALE)
, _textStorage(this, 't', (lUInt32)(TEXT_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), TEXT_CACHE_CHUNK_SIZE ) // persistent text node data storage
, _elemStorage(this, 'e', (lUInt32)(ELEM_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), ELEM_CACHE_CHUNK_SIZE ) // persistent element data storage
, _rectStorage(this, 'r', (lUInt32)(RECT_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), RECT_CACHE_CHUNK_SIZE ) // element render rect storage
, _styleStorage(this, 's', (lUInt32)(STYLE_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), STYLE_CACHE_CHUNK_SIZE ) // element style info storage
,_docProps(LVCreatePropsContainer())
,_docFlags(DOC_FLAG_DEFAULTS)
,_fontMap(113)

{
    memset( _textList, 0, sizeof(_textList) );
    memset( _elemList, 0, sizeof(_elemList) );
    // _docIndex assigned in ldomDocument constructor
}

tinyNodeCollection::tinyNodeCollection( tinyNodeCollection & v )
: _textCount(0)
, _textNextFree(0)
, _elemCount(0)
, _elemNextFree(0)
, _styles(STYLE_HASH_TABLE_SIZE)
, _fonts(FONT_HASH_TABLE_SIZE)
, _tinyElementCount(0)
, _itemCount(0)
#if BUILD_LITE!=1
, _renderedBlockCache( 256 )
, _cacheFile(NULL)
, _cacheFileStale(true)
, _cacheFileLeaveAsDirty(false)
, _mapped(false)
, _maperror(false)
, _mapSavingStage(0)
, _spaceWidthScalePercent(DEF_SPACE_WIDTH_SCALE_PERCENT)
, _minSpaceCondensingPercent(DEF_MIN_SPACE_CONDENSING_PERCENT)
, _unusedSpaceThresholdPercent(DEF_UNUSED_SPACE_THRESHOLD_PERCENT)
, _maxAddedLetterSpacingPercent(DEF_MAX_ADDED_LETTER_SPACING_PERCENT)
, _cjkWidthScalePercent(DEF_CJK_WIDTH_SCALE_PERCENT)
, _nodeStyleHash(0)
, _nodeDisplayStyleHash(NODE_DISPLAY_STYLE_HASH_UNINITIALIZED)
, _nodeDisplayStyleHashInitial(NODE_DISPLAY_STYLE_HASH_UNINITIALIZED)
, _nodeStylesInvalidIfLoadingReasons(0)
, _boxingWishedButPreventedByCache(false)
#endif
, _hangingPunctuationEnabled(v._hangingPunctuationEnabled)
, _renderBlockRenderingFlags(v._renderBlockRenderingFlags)
, _DOMVersionRequested(v._DOMVersionRequested)
, _interlineScaleFactor(v._interlineScaleFactor)
, _textStorage(this, 't', (lUInt32)(TEXT_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), TEXT_CACHE_CHUNK_SIZE ) // persistent text node data storage
, _elemStorage(this, 'e', (lUInt32)(ELEM_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), ELEM_CACHE_CHUNK_SIZE ) // persistent element data storage
, _rectStorage(this, 'r', (lUInt32)(RECT_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), RECT_CACHE_CHUNK_SIZE ) // element render rect storage
, _styleStorage(this, 's', (lUInt32)(STYLE_CACHE_UNPACKED_SPACE*_storageMaxUncompressedSizeFactor), STYLE_CACHE_CHUNK_SIZE ) // element style info storage
,_docProps(LVCreatePropsContainer())
,_docFlags(v._docFlags)
,_ua_stylesheet(v._ua_stylesheet)
,_stylesheet(v._stylesheet)
,_fontMap(113)
{
    memset( _textList, 0, sizeof(_textList) );
    memset( _elemList, 0, sizeof(_elemList) );
    // _docIndex assigned in ldomDocument constructor
}

bool tinyNodeCollection::setHangingPunctiationEnabled(bool value) {
    if (_hangingPunctuationEnabled != value) {
        _hangingPunctuationEnabled = value;
        return true;
    }
    return false;
}

bool tinyNodeCollection::setRenderBlockRenderingFlags(lUInt32 flags) {
    if (_renderBlockRenderingFlags != flags) {
        _renderBlockRenderingFlags = flags;
        // Check coherency and ensure dependencies of flags
        if (_renderBlockRenderingFlags & ~BLOCK_RENDERING_ENHANCED) // If any other flag is set,
            _renderBlockRenderingFlags |= BLOCK_RENDERING_ENHANCED; // set ENHANGED
        if (_renderBlockRenderingFlags & BLOCK_RENDERING_FLOAT_FLOATBOXES)
            _renderBlockRenderingFlags |= BLOCK_RENDERING_PREPARE_FLOATBOXES;
        if (_renderBlockRenderingFlags & BLOCK_RENDERING_PREPARE_FLOATBOXES)
            _renderBlockRenderingFlags |= BLOCK_RENDERING_WRAP_FLOATS;
        return true;
    }
    return false;
}

bool tinyNodeCollection::setDOMVersionRequested(lUInt32 version)
{
    if (_DOMVersionRequested != version) {
        _DOMVersionRequested = version;
        return true;
    }
    return false;
}

bool tinyNodeCollection::setInterlineScaleFactor(int value) {
    if (_interlineScaleFactor != value) {
        _interlineScaleFactor = value;
        return true;
    }
    return false;
}

#if BUILD_LITE!=1
bool tinyNodeCollection::openCacheFile()
{
    if ( _cacheFile )
        return true;
    CacheFile * f = new CacheFile(_DOMVersionRequested);
    //lString32 cacheFileName("/tmp/cr3swap.tmp");

    lString32 fname = getProps()->getStringDef( DOC_PROP_FILE_NAME, "noname" );
    //lUInt32 sz = (lUInt32)getProps()->getInt64Def(DOC_PROP_FILE_SIZE, 0);
    lUInt32 crc = (lUInt32)getProps()->getIntDef(DOC_PROP_FILE_CRC32, 0);

    if ( !ldomDocCache::enabled() ) {
        CRLog::error("Cannot open cached document: cache dir is not initialized");
        delete f;
        return false;
    }

    CRLog::info("ldomDocument::openCacheFile() - looking for cache file %s", UnicodeToUtf8(fname).c_str() );

    lString32 cache_path;
    LVStreamRef map = ldomDocCache::openExisting( fname, crc, getPersistenceFlags(), cache_path );
    if ( map.isNull() ) {
        delete f;
        return false;
    }
    CRLog::info("ldomDocument::openCacheFile() - cache file found, trying to read index %s", UnicodeToUtf8(fname).c_str() );

    if ( !f->open( map ) ) {
        delete f;
        return false;
    }
    CRLog::info("ldomDocument::openCacheFile() - index read successfully %s", UnicodeToUtf8(fname).c_str() );
    f->setCachePath(cache_path);
    _cacheFile = f;
    _textStorage.setCache( f );
    _elemStorage.setCache( f );
    _rectStorage.setCache( f );
    _styleStorage.setCache( f );
    _blobCache.setCacheFile( f );
    return true;
}

bool tinyNodeCollection::swapToCacheIfNecessary()
{
    if ( !_cacheFile || _mapped || _maperror)
        return false;
    return createCacheFile();
    //return swapToCache();
}

bool tinyNodeCollection::createCacheFile()
{
    if ( _cacheFile )
        return true;
    CacheFile * f = new CacheFile(_DOMVersionRequested);
    //lString32 cacheFileName("/tmp/cr3swap.tmp");

    lString32 fname = getProps()->getStringDef( DOC_PROP_FILE_NAME, "noname" );
    lUInt32 sz = (lUInt32)getProps()->getInt64Def(DOC_PROP_FILE_SIZE, 0);
    lUInt32 crc = (lUInt32)getProps()->getIntDef(DOC_PROP_FILE_CRC32, 0);

    if ( !ldomDocCache::enabled() ) {
        CRLog::error("Cannot swap: cache dir is not initialized");
        delete f;
        return false;
    }

    CRLog::info("ldomDocument::createCacheFile() - initialized swapping of document %s to cache file", UnicodeToUtf8(fname).c_str() );

    lString32 cache_path;
    LVStreamRef map = ldomDocCache::createNew( fname, crc, getPersistenceFlags(), sz, cache_path );
    if ( map.isNull() ) {
        CRLog::error("Cannot swap: failed to allocate cache map");
        delete f;
        return false;
    }

    if ( !f->create( map ) ) {
        CRLog::error("Cannot swap: failed to create map file");
        delete f;
        return false;
    }
    f->setCachePath(cache_path);
    _cacheFile = f;
    _mapped = true;
    _textStorage.setCache( f );
    _elemStorage.setCache( f );
    _rectStorage.setCache( f );
    _styleStorage.setCache( f );
    _blobCache.setCacheFile( f );
    setCacheFileStale(true);
    return true;
}

lString32 tinyNodeCollection::getCacheFilePath() {
    return _cacheFile != NULL ? _cacheFile->getCachePath() : lString32::empty_str;
}

void tinyNodeCollection::clearNodeStyle( lUInt32 dataIndex )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    _styles.release( info._styleIndex );
    _fonts.release( info._fontIndex );
    info._fontIndex = info._styleIndex = 0;
    _styleStorage.setStyleData( dataIndex, &info );
    _nodeStyleHash = 0;
}

void tinyNodeCollection::setNodeStyleIndex( lUInt32 dataIndex, lUInt16 index )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    if ( info._styleIndex!=index ) {
        info._styleIndex = index;
        _styleStorage.setStyleData( dataIndex, &info );
        _nodeStyleHash = 0;
    }
}

void tinyNodeCollection::setNodeFontIndex( lUInt32 dataIndex, lUInt16 index )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    if ( info._fontIndex!=index ) {
        info._fontIndex = index;
        _styleStorage.setStyleData( dataIndex, &info );
        _nodeStyleHash = 0;
    }
}

lUInt16 tinyNodeCollection::getNodeStyleIndex( lUInt32 dataIndex )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    return info._styleIndex;
}

css_style_ref_t tinyNodeCollection::getNodeStyle( lUInt32 dataIndex )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    css_style_ref_t res =  _styles.get( info._styleIndex );
    if ( !res.isNull() )
        _styles.addIndexRef(info._styleIndex);
#if DEBUG_DOM_STORAGE==1
    if ( res.isNull() && info._styleIndex!=0 ) {
        CRLog::error("Null style returned for index %d", (int)info._styleIndex);
    }
#endif
    return res;
}

font_ref_t tinyNodeCollection::getNodeFont( lUInt32 dataIndex )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    return _fonts.get( info._fontIndex );
}

void tinyNodeCollection::setNodeStyle( lUInt32 dataIndex, css_style_ref_t & v )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    _styles.cache( info._styleIndex, v );
#if DEBUG_DOM_STORAGE==1
    if ( info._styleIndex==0 ) {
        CRLog::error("tinyNodeCollection::setNodeStyle() styleIndex is 0 after caching");
    }
#endif
    _styleStorage.setStyleData( dataIndex, &info );
    _nodeStyleHash = 0;
}

void tinyNodeCollection::setNodeFont( lUInt32 dataIndex, font_ref_t & v )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    _fonts.cache( info._fontIndex, v );
    _styleStorage.setStyleData( dataIndex, &info );
    _nodeStyleHash = 0;
}

lUInt16 tinyNodeCollection::getNodeFontIndex( lUInt32 dataIndex )
{
    ldomNodeStyleInfo info;
    _styleStorage.getStyleData( dataIndex, &info );
    return info._fontIndex;
}

bool tinyNodeCollection::loadNodeData(lUInt16 type, ldomNode ** list, int nodecount)
{
    int count = ((nodecount + TNC_PART_LEN - 1) >> TNC_PART_SHIFT);
    for (lUInt16 i=0; i<count; i++) {
        int offs = i*TNC_PART_LEN;
        int sz = TNC_PART_LEN;
        if (offs + sz > nodecount) {
            sz = nodecount - offs;
        }

        lUInt8 * p;
        int buflen;
        if (!_cacheFile->read( type, i, p, buflen ))
            return false;
        if (!p || (unsigned)buflen != sizeof(ldomNode) * sz)
            return false;
        ldomNode * buf = (ldomNode *)p;
        if (sz == TNC_PART_LEN)
            list[i] = buf;
        else {
            // buf contains `sz' ldomNode items
            // _elemList, _textList (as `list' argument) must always be TNC_PART_LEN size
            // add into `list' zero filled (TNC_PART_LEN - sz) items
            list[i] = cr_realloc(buf, TNC_PART_LEN);
            if (NULL == list[i])
                return false;
            memset( list[i] + sz, 0, (TNC_PART_LEN - sz) * sizeof(ldomNode) );
        }
        for (int j=0; j<sz; j++) {
            list[i][j].setDocumentIndex( _docIndex );
            // validate loaded nodes: all non-null nodes should be marked as persistent, i.e. the actual node data: _data._pelem_addr, _data._ptext_addr,
            // NOT _data._elem_ptr, _data._text_ptr.
            // So we check this flag, but after setting document so that isNull() works correctly.
            // If the node is not persistent now, then _data._elem_ptr will be used, which then generate SEGFAULT.
            if (!list[i][j].isNull() && !list[i][j].isPersistent()) {
                CRLog::error("Invalid cached node, flag PERSISTENT are NOT set: segment=%d, index=%d", i, j);
                // list[i] will be freed in the caller method.
                return false;
            }
            if ( list[i][j].isElement() ) {
                // will be set by loadStyles/updateStyles
                //list[i][j]._data._pelem._styleIndex = 0;
                setNodeFontIndex( list[i][j]._handle._dataIndex, 0 );
                //list[i][j]._data._pelem._fontIndex = 0;
            }
        }
    }
    return true;
}

bool tinyNodeCollection::saveNodeData( lUInt16 type, ldomNode ** list, int nodecount )
{
    int count = ((nodecount+TNC_PART_LEN-1) >> TNC_PART_SHIFT);
    for (lUInt16 i=0; i<count; i++) {
        if (!list[i])
            continue;
        int offs = i*TNC_PART_LEN;
        int sz = TNC_PART_LEN;
        if (offs + sz > nodecount) {
            sz = nodecount - offs;
        }
        ldomNode buf[sz];
        memcpy(buf, list[i], sizeof(buf));
        for (int j = 0; j < sz; j++) {
            buf[j].setDocumentIndex(0);
            // On 64bits builds, this serialized ldomNode may have some
            // random data at the end, for being:
            //   union { [...] tinyElement * _elem_ptr; [...] lUInt32 _ptext_addr; [...] lUInt32 _nextFreeIndex }
            // To get "reproducible" cache files with a same file checksum, we'd
            // rather have the remains of the _elem_ptr sets to 0
#if __SIZEOF_POINTER__ == 8 // 64-bit
            lUInt32 tmp = buf[j]._data._nextFreeIndex; // save 32bits part
            buf[j]._data._elem_ptr = 0;                // clear 64bits area
            buf[j]._data._nextFreeIndex = tmp;         // restore 32bits part
#endif
        }
        if (!_cacheFile->write(type, i, (lUInt8*)buf, sizeof(buf), COMPRESS_NODE_DATA))
            crFatalError(-1, "Cannot write node data");
    }
    return true;
}

#define NODE_INDEX_MAGIC 0x19283746
bool tinyNodeCollection::saveNodeData()
{
    SerialBuf buf(12, true);
    buf << (lUInt32)NODE_INDEX_MAGIC << (lUInt32)_elemCount << (lUInt32)_textCount;
    if ( !saveNodeData( CBT_ELEM_NODE, _elemList, _elemCount+1 ) )
        return false;
    if ( !saveNodeData( CBT_TEXT_NODE, _textList, _textCount+1 ) )
        return false;
    if ( !_cacheFile->write(CBT_NODE_INDEX, buf, COMPRESS_NODE_DATA) )
        return false;
    return true;
}

bool tinyNodeCollection::loadNodeData()
{
    SerialBuf buf(0, true);
    if ( !_cacheFile->read((lUInt16)CBT_NODE_INDEX, buf) )
        return false;
    lUInt32 magic;
    lInt32 elemcount;
    lInt32 textcount;
    buf >> magic >> elemcount >> textcount;
    if ( magic != NODE_INDEX_MAGIC ) {
        return false;
    }
    if ( elemcount<=0 )
        return false;
    if ( textcount<=0 )
        return false;
    ldomNode * elemList[TNC_PART_COUNT] = { 0 };
    ldomNode * textList[TNC_PART_COUNT] = { 0 };
    if ( !loadNodeData( CBT_ELEM_NODE, elemList, elemcount+1 ) ) {
        for ( int i=0; i<TNC_PART_COUNT; i++ )
            if ( elemList[i] )
                free( elemList[i] );
        return false;
    }
    if ( !loadNodeData( CBT_TEXT_NODE, textList, textcount+1 ) ) {
        for ( int i=0; i<TNC_PART_COUNT; i++ )
            if ( textList[i] )
                free( textList[i] );
        // Also clean elemList previously successfully loaded, to avoid mem leak
        for ( int i=0; i<TNC_PART_COUNT; i++ )
            if ( elemList[i] )
                free( elemList[i] );
        return false;
    }
    for ( int i=0; i<TNC_PART_COUNT; i++ ) {
        if ( _elemList[i] )
            free( _elemList[i] );
        if ( _textList[i] )
            free( _textList[i] );
    }
    memcpy( _elemList, elemList, sizeof(elemList) );
    memcpy( _textList, textList, sizeof(textList) );
    _elemCount = elemcount;
    _textCount = textcount;
    return true;
}
#endif  // BUILD_LITE!=1

/// get ldomNode instance pointer
ldomNode * tinyNodeCollection::getTinyNode( lUInt32 index )
{
    if ( !index )
        return NULL;
    if ( index & 1 ) // element
        return &(_elemList[index>>TNC_PART_INDEX_SHIFT][(index>>4)&TNC_PART_MASK]);
    else // text
        return &(_textList[index>>TNC_PART_INDEX_SHIFT][(index>>4)&TNC_PART_MASK]);
}

/// allocate new tiny node
ldomNode * tinyNodeCollection::allocTinyNode( int type )
{
    ldomNode * res;
    if ( type & 1 ) {
        // allocate Element
        if ( _elemNextFree ) {
            // reuse existing free item
            int index = (_elemNextFree << 4) | type;
            res = getTinyNode(index);
            res->_handle._dataIndex = index;
            _elemNextFree = res->_data._nextFreeIndex;
        } else {
            // create new item
            _elemCount++;
            int idx = _elemCount >> TNC_PART_SHIFT;
            if (idx >= TNC_PART_COUNT)
                crFatalError(1003, "allocTinyNode: can't create any more element nodes (hard limit)");
            ldomNode * part = _elemList[idx];
            if ( !part ) {
                part = (ldomNode*)calloc(TNC_PART_LEN, sizeof(*part));
                _elemList[idx] = part;
            }
            res = &part[_elemCount & TNC_PART_MASK];
            res->setDocumentIndex( _docIndex );
            res->_handle._dataIndex = (_elemCount << 4) | type;
        }
        _itemCount++;
    } else {
        // allocate Text
        if ( _textNextFree ) {
            // reuse existing free item
            int index = (_textNextFree << 4) | type;
            res = getTinyNode(index);
            res->_handle._dataIndex = index;
            _textNextFree = res->_data._nextFreeIndex;
        } else {
            // create new item
            _textCount++;
            if (_textCount >= (TNC_PART_COUNT << TNC_PART_SHIFT))
                crFatalError(1003, "allocTinyNode: can't create any more text nodes (hard limit)");
            ldomNode * part = _textList[_textCount >> TNC_PART_SHIFT];
            if ( !part ) {
                part = (ldomNode*)calloc(TNC_PART_LEN, sizeof(*part));
                _textList[ _textCount >> TNC_PART_SHIFT ] = part;
            }
            res = &part[_textCount & TNC_PART_MASK];
            res->setDocumentIndex( _docIndex );
            res->_handle._dataIndex = (_textCount << 4) | type;
        }
        _itemCount++;
    }
    _nodeStyleHash = 0;
    return res;
}

void tinyNodeCollection::recycleTinyNode( lUInt32 index )
{
    if ( index & 1 ) {
        // element
        index >>= 4;
        ldomNode * part = _elemList[index >> TNC_PART_SHIFT];
        ldomNode * p = &part[index & TNC_PART_MASK];
        p->_handle._dataIndex = 0; // indicates NULL node
        p->_data._nextFreeIndex = _elemNextFree;
        _elemNextFree = index;
        _itemCount--;
    } else {
        // text
        index >>= 4;
        ldomNode * part = _textList[index >> TNC_PART_SHIFT];
        ldomNode * p = &part[index & TNC_PART_MASK];
        p->_handle._dataIndex = 0; // indicates NULL node
        p->_data._nextFreeIndex = _textNextFree;
        _textNextFree = index;
        _itemCount--;
    }
    _nodeStyleHash = 0;
}

tinyNodeCollection::~tinyNodeCollection()
{
#if BUILD_LITE!=1
    if ( _cacheFile )
        delete _cacheFile;
#endif
    // clear all elem parts
    for ( int partindex = 0; partindex<=(_elemCount>>TNC_PART_SHIFT); partindex++ ) {
        ldomNode * part = _elemList[partindex];
        if ( part ) {
            int n0 = TNC_PART_LEN * partindex;
            for ( int i=0; i<TNC_PART_LEN && n0+i<=_elemCount; i++ )
                part[i].onCollectionDestroy();
            free(part);
            _elemList[partindex] = NULL;
        }
    }
    // clear all text parts
    for ( int partindex = 0; partindex<=(_textCount>>TNC_PART_SHIFT); partindex++ ) {
        ldomNode * part = _textList[partindex];
        if ( part ) {
            int n0 = TNC_PART_LEN * partindex;
            for ( int i=0; i<TNC_PART_LEN && n0+i<=_textCount; i++ )
                part[i].onCollectionDestroy();
            free(part);
            _textList[partindex] = NULL;
        }
    }
    // document unregistered in ldomDocument destructor
}

#if BUILD_LITE!=1
/// put all objects into persistent storage
void tinyNodeCollection::persist( CRTimerUtil & maxTime )
{
    CRLog::info("lxmlDocBase::persist() invoked - converting all nodes to persistent objects");
    // elements
    for ( int partindex = 0; partindex<=(_elemCount>>TNC_PART_SHIFT); partindex++ ) {
        ldomNode * part = _elemList[partindex];
        if ( part ) {
            int n0 = TNC_PART_LEN * partindex;
            for ( int i=0; i<TNC_PART_LEN && n0+i<=_elemCount; i++ )
                if ( !part[i].isNull() && !part[i].isPersistent() ) {
                    part[i].persist();
                    if (maxTime.expired())
                        return;
                }
        }
    }
    //_cacheFile->flush(false); // intermediate flush
    if ( maxTime.expired() )
        return;
    // texts
    for ( int partindex = 0; partindex<=(_textCount>>TNC_PART_SHIFT); partindex++ ) {
        ldomNode * part = _textList[partindex];
        if ( part ) {
            int n0 = TNC_PART_LEN * partindex;
            for ( int i=0; i<TNC_PART_LEN && n0+i<=_textCount; i++ )
                if ( !part[i].isNull() && !part[i].isPersistent() ) {
                    //CRLog::trace("before persist");
                    part[i].persist();
                    //CRLog::trace("after persist");
                    if (maxTime.expired())
                        return;
                }
        }
    }
    //_cacheFile->flush(false); // intermediate flush
}
#endif


/*

  Struct Node
  { document, nodeid&type, address }

  Data Offset format

  Chunk index, offset, type.

  getDataPtr( lUInt32 address )
  {
     return (address & TYPE_MASK) ? textStorage.get( address & ~TYPE_MASK ) : elementStorage.get( address & ~TYPE_MASK );
  }

  index->instance, data
  >
  [index] { vtable, doc, id, dataptr } // 16 bytes per node


 */


/// saves all unsaved chunks to cache file
bool ldomDataStorageManager::save( CRTimerUtil & maxTime )
{
    bool res = true;
#if BUILD_LITE!=1
    if ( !_cache )
        return true;
    for ( int i=0; i<_chunks.length(); i++ ) {
        if ( !_chunks[i]->save() ) {
            res = false;
            break;
        }
        //CRLog::trace("time elapsed: %d", (int)maxTime.elapsed());
        if (maxTime.expired())
            return res;
//        if ( (i&3)==3 &&  maxTime.expired() )
//            return res;
    }
    if (!maxTime.infinite())
        _cache->flush(false, maxTime); // intermediate flush
    if ( maxTime.expired() )
        return res;
    if ( !res )
        return false;
    // save chunk index
    int n = _chunks.length();
    SerialBuf buf(n*4+4, true);
    buf << (lUInt32)n;
    for ( int i=0; i<n; i++ ) {
        buf << (lUInt32)_chunks[i]->_bufpos;
    }
    res = _cache->write( cacheType(), 0xFFFF, buf, COMPRESS_NODE_STORAGE_DATA );
    if ( !res ) {
        CRLog::error("ldomDataStorageManager::save() - Cannot write chunk index");
    }
#endif
    return res;
}

/// load chunk index from cache file
bool ldomDataStorageManager::load()
{
#if BUILD_LITE!=1
    if ( !_cache )
        return false;
    //load chunk index
    SerialBuf buf(0, true);
    if ( !_cache->read( cacheType(), 0xFFFF, buf ) ) {
        CRLog::error("ldomDataStorageManager::load() - Cannot read chunk index");
        return false;
    }
    lUInt32 n;
    buf >> n;
    if (n > 10000)
        return false; // invalid
    _recentChunk = NULL;
    _activeChunk = NULL;
    _chunks.clear();
    lUInt32 compsize = 0;
    lUInt32 uncompsize = 0;
    for (lUInt32 i=0; i<n; i++ ) {
        buf >> uncompsize;
        if ( buf.error() ) {
            _chunks.clear();
            return false;
        }
        _chunks.add( new ldomTextStorageChunk( this, (lUInt16)i,compsize, uncompsize ) );
    }
    return true;
#else
    return false;
#endif
}

/// get chunk pointer and update usage data
ldomTextStorageChunk * ldomDataStorageManager::getChunk( lUInt32 address )
{
    ldomTextStorageChunk * chunk = _chunks[address>>16];
    if ( chunk!=_recentChunk ) {
        if ( chunk->_prevRecent )
            chunk->_prevRecent->_nextRecent = chunk->_nextRecent;
        if ( chunk->_nextRecent )
            chunk->_nextRecent->_prevRecent = chunk->_prevRecent;
        chunk->_prevRecent = NULL;
        if (((chunk->_nextRecent = _recentChunk)))
            _recentChunk->_prevRecent = chunk;
        _recentChunk = chunk;
    }
    chunk->ensureUnpacked();
    return chunk;
}

void ldomDataStorageManager::setCache( CacheFile * cache )
{
    _cache = cache;
}

/// type
lUInt16 ldomDataStorageManager::cacheType()
{
    switch ( _type ) {
    case 't':
        return CBT_TEXT_DATA;
    case 'e':
        return CBT_ELEM_DATA;
    case 'r':
        return CBT_RECT_DATA;
    case 's':
        return CBT_ELEM_STYLE_DATA;
    }
    return 0;
}

/// get or allocate space for element style data item
void ldomDataStorageManager::getStyleData( lUInt32 elemDataIndex, ldomNodeStyleInfo * dst )
{
    // assume storage has raw data chunks
    int index = elemDataIndex>>4; // element sequential index
    int chunkIndex = index >> STYLE_DATA_CHUNK_ITEMS_SHIFT;
    while ( _chunks.length() <= chunkIndex ) {
        //if ( _chunks.length()>0 )
        //    _chunks[_chunks.length()-1]->compact();
        _chunks.add( new ldomTextStorageChunk(STYLE_DATA_CHUNK_SIZE, this, _chunks.length()) );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
    }
    ldomTextStorageChunk * chunk = getChunk( chunkIndex<<16 );
    int offsetIndex = index & STYLE_DATA_CHUNK_MASK;
    chunk->getRaw( offsetIndex * sizeof(ldomNodeStyleInfo), sizeof(ldomNodeStyleInfo), (lUInt8 *)dst );
}

/// set element style data item
void ldomDataStorageManager::setStyleData( lUInt32 elemDataIndex, const ldomNodeStyleInfo * src )
{
    // assume storage has raw data chunks
    int index = elemDataIndex>>4; // element sequential index
    int chunkIndex = index >> STYLE_DATA_CHUNK_ITEMS_SHIFT;
    while ( _chunks.length() <= chunkIndex ) {
        //if ( _chunks.length()>0 )
        //    _chunks[_chunks.length()-1]->compact();
        _chunks.add( new ldomTextStorageChunk(STYLE_DATA_CHUNK_SIZE, this, _chunks.length()) );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
    }
    ldomTextStorageChunk * chunk = getChunk( chunkIndex<<16 );
    int offsetIndex = index & STYLE_DATA_CHUNK_MASK;
    chunk->setRaw( offsetIndex * sizeof(ldomNodeStyleInfo), sizeof(ldomNodeStyleInfo), (const lUInt8 *)src );
}


/// get or allocate space for rect data item
void ldomDataStorageManager::getRendRectData( lUInt32 elemDataIndex, lvdomElementFormatRec * dst )
{
    // assume storage has raw data chunks
    int index = elemDataIndex>>4; // element sequential index
    int chunkIndex = index >> RECT_DATA_CHUNK_ITEMS_SHIFT;
    while ( _chunks.length() <= chunkIndex ) {
        //if ( _chunks.length()>0 )
        //    _chunks[_chunks.length()-1]->compact();
        _chunks.add( new ldomTextStorageChunk(RECT_DATA_CHUNK_SIZE, this, _chunks.length()) );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
    }
    ldomTextStorageChunk * chunk = getChunk( chunkIndex<<16 );
    int offsetIndex = index & RECT_DATA_CHUNK_MASK;
    chunk->getRaw( offsetIndex * sizeof(lvdomElementFormatRec), sizeof(lvdomElementFormatRec), (lUInt8 *)dst );
}

/// set rect data item
void ldomDataStorageManager::setRendRectData( lUInt32 elemDataIndex, const lvdomElementFormatRec * src )
{
    // assume storage has raw data chunks
    int index = elemDataIndex>>4; // element sequential index
    int chunkIndex = index >> RECT_DATA_CHUNK_ITEMS_SHIFT;
    while ( _chunks.length() <= chunkIndex ) {
        //if ( _chunks.length()>0 )
        //    _chunks[_chunks.length()-1]->compact();
        _chunks.add( new ldomTextStorageChunk(RECT_DATA_CHUNK_SIZE, this, _chunks.length()) );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
    }
    ldomTextStorageChunk * chunk = getChunk( chunkIndex<<16 );
    int offsetIndex = index & RECT_DATA_CHUNK_MASK;
    chunk->setRaw( offsetIndex * sizeof(lvdomElementFormatRec), sizeof(lvdomElementFormatRec), (const lUInt8 *)src );
}

#if BUILD_LITE!=1
lUInt32 ldomDataStorageManager::allocText( lUInt32 dataIndex, lUInt32 parentIndex, const lString8 & text )
{
    if ( !_activeChunk ) {
        _activeChunk = new ldomTextStorageChunk(this, _chunks.length());
        _chunks.add( _activeChunk );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
    }
    int offset = _activeChunk->addText( dataIndex, parentIndex, text );
    if ( offset<0 ) {
        // no space in current chunk, add one more chunk
        //_activeChunk->compact();
        _activeChunk = new ldomTextStorageChunk(this, _chunks.length());
        _chunks.add( _activeChunk );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
        offset = _activeChunk->addText( dataIndex, parentIndex, text );
        if ( offset<0 )
            crFatalError(1001, "Unexpected error while allocation of text");
    }
    return offset | (_activeChunk->getIndex()<<16);
}

lUInt32 ldomDataStorageManager::allocElem( lUInt32 dataIndex, lUInt32 parentIndex, lUInt32 childCount, lUInt32 attrCount )
{
    if ( !_activeChunk ) {
        _activeChunk = new ldomTextStorageChunk(this, _chunks.length());
        _chunks.add( _activeChunk );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
    }
    int offset = _activeChunk->addElem( dataIndex, parentIndex, childCount, attrCount );
    if ( offset<0 ) {
        // no space in current chunk, add one more chunk
        //_activeChunk->compact();
        _activeChunk = new ldomTextStorageChunk(this, _chunks.length());
        _chunks.add( _activeChunk );
        getChunk( (_chunks.length()-1)<<16 );
        compact( 0 );
        offset = _activeChunk->addElem( dataIndex, parentIndex, childCount, attrCount );
        if ( offset<0 )
            crFatalError(1002, "Unexpected error while allocation of element");
    }
    return offset | (_activeChunk->getIndex()<<16);
}

/// call to invalidate chunk if content is modified
void ldomDataStorageManager::modified( lUInt32 addr )
{
    ldomTextStorageChunk * chunk = getChunk(addr);
    chunk->modified();
}

/// change node's parent
bool ldomDataStorageManager::setParent( lUInt32 address, lUInt32 parent )
{
    ldomTextStorageChunk * chunk = getChunk(address);
    return chunk->setParent(address&0xFFFF, parent);
}

/// free data item
void ldomDataStorageManager::freeNode( lUInt32 addr )
{
    ldomTextStorageChunk * chunk = getChunk(addr);
    chunk->freeNode(addr&0xFFFF);
}


lString8 ldomDataStorageManager::getText( lUInt32 address )
{
    ldomTextStorageChunk * chunk = getChunk(address);
    return chunk->getText(address&0xFFFF);
}

/// get pointer to element data
ElementDataStorageItem * ldomDataStorageManager::getElem( lUInt32 addr )
{
    ldomTextStorageChunk * chunk = getChunk(addr);
    return chunk->getElem(addr&0xFFFF);
}

/// returns node's parent by address
lUInt32 ldomDataStorageManager::getParent( lUInt32 addr )
{
    ldomTextStorageChunk * chunk = getChunk(addr);
    return chunk->getElem(addr&0xFFFF)->parentIndex;
}
#endif

void ldomDataStorageManager::compact( lUInt32 reservedSpace, const ldomTextStorageChunk* excludedChunk )
{
#if BUILD_LITE!=1
    if ( _uncompressedSize + reservedSpace > _maxUncompressedSize + _maxUncompressedSize/10 ) { // allow +10% overflow
        if (!_maxSizeReachedWarned) {
            // Log once to stdout that we reached maxUncompressedSize, so we can know
            // of this fact and consider it as a possible cause for crengine bugs
            printf("CRE WARNING: storage for %s reached max allowed uncompressed size (%u > %u)\n",
                (_type == 't' ? "TEXT NODES" : (_type == 'e' ? "ELEMENTS" : (_type == 'r' ? "RENDERED RECTS" : (_type == 's' ? "ELEMENTS' STYLE DATA" : "OTHER")))),
                _uncompressedSize, _maxUncompressedSize);
            printf("             consider setting or increasing 'cre_storage_size_factor'\n");
            _maxSizeReachedWarned = true; // warn only once
        }
        _owner->setCacheFileStale(true); // we may write: consider cache file stale
        // do compacting
        lUInt32 sumsize = reservedSpace;
        for ( ldomTextStorageChunk * p = _recentChunk; p; p = p->_nextRecent ) {
			if ( (p->_bufsize + sumsize < _maxUncompressedSize)
					|| (p == _activeChunk && reservedSpace < 0xFFFFFFF)
					|| (p == excludedChunk) ) {
				// fits
				sumsize += p->_bufsize;
			} else {
				if ( !_cache )
					_owner->createCacheFile();
				if ( _cache ) {
					if ( !p->swapToCache(true) ) {
						crFatalError(111, "Swap file writing error!");
					}
				}
			}
        }

    }
#endif
}

// max 512K of uncompressed data (~8 chunks)
#define DEF_MAX_UNCOMPRESSED_SIZE 0x80000
ldomDataStorageManager::ldomDataStorageManager( tinyNodeCollection * owner, char type, lUInt32 maxUnpackedSize, lUInt32 chunkSize )
: _owner( owner )
, _activeChunk(NULL)
, _recentChunk(NULL)
, _cache(NULL)
, _uncompressedSize(0)
, _maxUncompressedSize(maxUnpackedSize)
, _chunkSize(chunkSize)
, _type(type)
, _maxSizeReachedWarned(false)
{
}

ldomDataStorageManager::~ldomDataStorageManager()
{
}

/// create chunk to be read from cache file
ldomTextStorageChunk::ldomTextStorageChunk(ldomDataStorageManager * manager, lUInt16 index, lUInt32 compsize, lUInt32 uncompsize)
	: _manager(manager)
	, _nextRecent(NULL)
	, _prevRecent(NULL)
	, _buf(NULL)   /// buffer for uncompressed data
	, _bufsize(0)    /// _buf (uncompressed) area size, bytes
	, _bufpos(uncompsize)     /// _buf (uncompressed) data write position (for appending of new data)
	, _index(index)      /// ? index of chunk in storage
	, _type( manager->_type )
	, _saved(true)
{
    CR_UNUSED(compsize);
}

ldomTextStorageChunk::ldomTextStorageChunk(lUInt32 preAllocSize, ldomDataStorageManager * manager, lUInt16 index)
	: _manager(manager)
	, _nextRecent(NULL)
	, _prevRecent(NULL)
	, _buf(NULL)   /// buffer for uncompressed data
	, _bufsize(preAllocSize)    /// _buf (uncompressed) area size, bytes
	, _bufpos(preAllocSize)     /// _buf (uncompressed) data write position (for appending of new data)
	, _index(index)      /// ? index of chunk in storage
	, _type( manager->_type )
	, _saved(false)
{
    _buf = (lUInt8*)calloc(preAllocSize, sizeof(*_buf));
    _manager->_uncompressedSize += _bufsize;
}

ldomTextStorageChunk::ldomTextStorageChunk(ldomDataStorageManager * manager, lUInt16 index)
	: _manager(manager)
	, _nextRecent(NULL)
	, _prevRecent(NULL)
	, _buf(NULL)   /// buffer for uncompressed data
	, _bufsize(0)    /// _buf (uncompressed) area size, bytes
	, _bufpos(0)     /// _buf (uncompressed) data write position (for appending of new data)
	, _index(index)      /// ? index of chunk in storage
	, _type( manager->_type )
	, _saved(false)
{
}

#if BUILD_LITE!=1
/// saves data to cache file, if unsaved
bool ldomTextStorageChunk::save()
{
    if ( !_saved )
        return swapToCache(false);
    return true;
}
#endif

ldomTextStorageChunk::~ldomTextStorageChunk()
{
    setunpacked(NULL, 0);
}


#if BUILD_LITE!=1
/// pack data, and remove unpacked, put packed data to cache file
bool ldomTextStorageChunk::swapToCache( bool removeFromMemory )
{
    if ( !_manager->_cache )
        return true;
    if ( _buf ) {
        if ( !_saved && _manager->_cache) {
#if DEBUG_DOM_STORAGE==1
            CRLog::debug("Writing %d bytes of chunk %c%d to cache", _bufpos, _type, _index);
#endif
            if ( !_manager->_cache->write( _manager->cacheType(), _index, _buf, _bufpos, COMPRESS_NODE_STORAGE_DATA) ) {
                CRLog::error("Error while swapping of chunk %c%d to cache file", _type, _index);
                crFatalError(-1, "Error while swapping of chunk to cache file");
                return false;
            }
            _saved = true;
        }
    }
    if ( removeFromMemory ) {
        setunpacked(NULL, 0);
    }
    return true;
}

/// read packed data from cache
bool ldomTextStorageChunk::restoreFromCache()
{
    if ( _buf )
        return true;
    if ( !_saved )
        return false;
    int size;
    if ( !_manager->_cache->read( _manager->cacheType(), _index, _buf, size ) )
        return false;
    _bufsize = size;
    _manager->_uncompressedSize += _bufsize;
#if DEBUG_DOM_STORAGE==1
    CRLog::debug("Read %d bytes of chunk %c%d from cache", _bufsize, _type, _index);
#endif
    return true;
}
#endif

/// get raw data bytes
void ldomTextStorageChunk::getRaw( int offset, int size, lUInt8 * buf )
{
#ifdef _DEBUG
    if ( !_buf || offset+size>(int)_bufpos || offset+size>(int)_bufsize )
        crFatalError(123, "ldomTextStorageChunk: Invalid raw data buffer position");
#endif
    memcpy( buf, _buf+offset, size );
}

/// set raw data bytes
void ldomTextStorageChunk::setRaw( int offset, int size, const lUInt8 * buf )
{
#ifdef _DEBUG
    if ( !_buf || offset+size>(int)_bufpos || offset+size>(int)_bufsize )
        crFatalError(123, "ldomTextStorageChunk: Invalid raw data buffer position");
#endif
    if (memcmp(_buf+offset, buf, size) != 0) {
        memcpy(_buf+offset, buf, size);
        modified();
    }
}


/// returns free space in buffer
int ldomTextStorageChunk::space()
{
    return _bufsize - _bufpos;
}

#if BUILD_LITE!=1
/// returns free space in buffer
int ldomTextStorageChunk::addText( lUInt32 dataIndex, lUInt32 parentIndex, const lString8 & text )
{
    lUInt32 itemsize = (sizeof(TextDataStorageItem)+text.length()-2 + 15) & 0xFFFFFFF0;
    if ( !_buf ) {
        // create new buffer, if necessary
        _bufsize = _manager->_chunkSize > itemsize ? _manager->_chunkSize : itemsize;
        _buf = (lUInt8*)calloc(_bufsize, sizeof(*_buf));
        _bufpos = 0;
        _manager->_uncompressedSize += _bufsize;
    }
    if ( _bufsize - _bufpos < itemsize )
        return -1;
    TextDataStorageItem * p = (TextDataStorageItem*)(_buf + _bufpos);
    p->sizeDiv16 = (lUInt16)(itemsize >> 4);
    p->dataIndex = dataIndex;
    p->parentIndex = parentIndex;
    p->type = LXML_TEXT_NODE;
    p->length = (lUInt16)text.length();
    memcpy(p->text, text.c_str(), p->length);
    int res = _bufpos >> 4;
    _bufpos += itemsize;
    return res;
}

/// adds new element item to buffer, returns offset inside chunk of stored data
int ldomTextStorageChunk::addElem(lUInt32 dataIndex, lUInt32 parentIndex, lUInt32 childCount, lUInt32 attrCount)
{
    lUInt32 itemsize = (sizeof(ElementDataStorageItem) + attrCount*(sizeof(lUInt16)*2 + sizeof(lUInt32)) + childCount*sizeof(lUInt32) - sizeof(lUInt32) + 15) & 0xFFFFFFF0;
    if ( !_buf ) {
        // create new buffer, if necessary
        _bufsize = _manager->_chunkSize > itemsize ? _manager->_chunkSize : itemsize;
        _buf = (lUInt8*)calloc(_bufsize, sizeof(*_buf));
        _bufpos = 0;
        _manager->_uncompressedSize += _bufsize;
    }
    if ( _bufsize - _bufpos < itemsize )
        return -1;
    ElementDataStorageItem *item = (ElementDataStorageItem *)(_buf + _bufpos);
    if ( item ) {
        item->sizeDiv16 = (lUInt16)(itemsize >> 4);
        item->dataIndex = dataIndex;
        item->parentIndex = parentIndex;
        item->type = LXML_ELEMENT_NODE;
        item->parentIndex = parentIndex;
        item->attrCount = (lUInt16)attrCount;
        item->childCount = childCount;
    }
    int res = _bufpos >> 4;
    _bufpos += itemsize;
    return res;
}

/// set node parent by offset
bool ldomTextStorageChunk::setParent( int offset, lUInt32 parentIndex )
{
    offset <<= 4;
    if ( offset>=0 && offset<(int)_bufpos ) {
        TextDataStorageItem * item = (TextDataStorageItem *)(_buf+offset);
        if ( (int)parentIndex!=item->parentIndex ) {
            item->parentIndex = parentIndex;
            modified();
            return true;
        } else
            return false;
    }
    CRLog::error("Offset %d is out of bounds (%d) for storage chunk %c%d, chunkCount=%d", offset, this->_bufpos, this->_type, this->_index, _manager->_chunks.length() );
    return false;
}


/// get text node parent by offset
lUInt32 ldomTextStorageChunk::getParent( int offset )
{
    offset <<= 4;
    if ( offset>=0 && offset<(int)_bufpos ) {
        TextDataStorageItem * item = (TextDataStorageItem *)(_buf+offset);
        return item->parentIndex;
    }
    CRLog::error("Offset %d is out of bounds (%d) for storage chunk %c%d, chunkCount=%d", offset, this->_bufpos, this->_type, this->_index, _manager->_chunks.length() );
    return 0;
}

/// get pointer to element data
ElementDataStorageItem * ldomTextStorageChunk::getElem( int offset  )
{
    offset <<= 4;
    if ( offset>=0 && offset<(int)_bufpos ) {
        ElementDataStorageItem * item = (ElementDataStorageItem *)(_buf+offset);
        return item;
    }
    CRLog::error("Offset %d is out of bounds (%d) for storage chunk %c%d, chunkCount=%d", offset, this->_bufpos, this->_type, this->_index, _manager->_chunks.length() );
    return NULL;
}
#endif


/// call to invalidate chunk if content is modified
void ldomTextStorageChunk::modified()
{
    if ( !_buf ) {
        CRLog::error("Modified is called for node which is not in memory");
    }
    _saved = false;
}

#if BUILD_LITE!=1
/// free data item
void ldomTextStorageChunk::freeNode( int offset )
{
    offset <<= 4;
    if ( _buf && offset>=0 && offset<(int)_bufpos ) {
        TextDataStorageItem * item = (TextDataStorageItem *)(_buf+offset);
        if ( (item->type==LXML_TEXT_NODE || item->type==LXML_ELEMENT_NODE) && item->dataIndex ) {
            item->type = LXML_NO_DATA;
            item->dataIndex = 0;
            modified();
        }
    }
}

/// get text item from buffer by offset
lString8 ldomTextStorageChunk::getText( int offset )
{
    offset <<= 4;
    if ( _buf && offset>=0 && offset<(int)_bufpos ) {
        TextDataStorageItem * item = (TextDataStorageItem *)(_buf+offset);
        return item->getText8();
    }
    return lString8::empty_str;
}
#endif

void ldomTextStorageChunk::setunpacked( const lUInt8 * buf, int bufsize )
{
    if ( _buf ) {
        _manager->_uncompressedSize -= _bufsize;
        free(_buf);
        _buf = NULL;
        _bufsize = 0;
    }
    if ( buf && bufsize ) {
        _bufsize = bufsize;
        _bufpos = bufsize;
        _buf = (lUInt8 *)malloc( sizeof(lUInt8) * bufsize );
        _manager->_uncompressedSize += _bufsize;
        memcpy( _buf, buf, bufsize );
    }
}

/// unpacks chunk, if packed; checks storage space, compact if necessary
void ldomTextStorageChunk::ensureUnpacked()
{
#if BUILD_LITE!=1
    if ( !_buf ) {
        if ( _saved ) {
            if ( !restoreFromCache() ) {
                CRTimerUtil timer;
                timer.infinite();
                _manager->_cache->flush(false,timer);
                CRLog::warn( "restoreFromCache() failed for chunk %c%d, will try after flush", _type, _index);
            if ( !restoreFromCache() ) {
                CRLog::error( "restoreFromCache() failed for chunk %c%d", _type, _index);
                crFatalError( 111, "restoreFromCache() failed for chunk");
                }
            }
            _manager->compact( 0, this );
        }
    } else {
        // compact
    }
#endif
}









// moved to .cpp to hide implementation
// fastDOM
class ldomAttributeCollection
{
private:
    lUInt16 _len;
    lUInt16 _size;
    lxmlAttribute * _list;
public:
    ldomAttributeCollection()
    : _len(0), _size(0), _list(NULL)
    {
    }
    ~ldomAttributeCollection()
    {
        if (_list)
            free(_list);
    }
    lxmlAttribute * operator [] (int index) { return &_list[index]; }
    const lxmlAttribute * operator [] (int index) const { return &_list[index]; }
    lUInt16 length() const
    {
        return _len;
    }
    lUInt32 get( lUInt16 nsId, lUInt16 attrId ) const
    {
        for (lUInt16 i=0; i<_len; i++)
        {
            if (_list[i].compare( nsId, attrId ))
                return _list[i].index;
        }
        return LXML_ATTR_VALUE_NONE;
    }
    void set( lUInt16 nsId, lUInt16 attrId, lUInt32 valueIndex )
    {
        // find existing
        for (lUInt16 i=0; i<_len; i++)
        {
            if (_list[i].compare( nsId, attrId ))
            {
                _list[i].index = valueIndex;
                return;
            }
        }
        // add
        if (_len>=_size)
        {
            _size += 4;
            _list = cr_realloc( _list, _size );
        }
        _list[ _len++ ].setData(nsId, attrId, valueIndex);
    }
    void add( lUInt16 nsId, lUInt16 attrId, lUInt32 valueIndex )
    {
        // find existing
        if (_len>=_size)
        {
            _size += 4;
            _list = cr_realloc( _list, _size );
        }
        _list[ _len++ ].setData(nsId, attrId, valueIndex);
    }
    void add( const lxmlAttribute * v )
    {
        // find existing
        if (_len>=_size)
        {
            _size += 4;
            _list = cr_realloc( _list, _size );
        }
        _list[ _len++ ] = *v;
    }
};


/*
class simpleLogFile
{
public:
    FILE * f;
    simpleLogFile(const char * fname) { f = fopen( fname, "wt" STDIO_CLOEXEC ); }
    ~simpleLogFile() { if (f) fclose(f); }
    simpleLogFile & operator << ( const char * str ) { fprintf( f, "%s", str ); fflush( f ); return *this; }
    simpleLogFile & operator << ( int d ) { fprintf( f, "%d(0x%X) ", d, d ); fflush( f ); return *this; }
    simpleLogFile & operator << ( const lChar32 * str )
    {
        if (str)
        {
            for (; *str; str++ )
            {
                fputc( *str >= 32 && *str<127 ? *str : '?', f );
            }
        }
        fflush( f );
        return *this;
    }
};

simpleLogFile logfile("logfile.log");
*/



/////////////////////////////////////////////////////////////////
/// lxmlDocument


lxmlDocBase::lxmlDocBase( int /*dataBufSize*/ )
: tinyNodeCollection()
, _elementNameTable(MAX_ELEMENT_TYPE_ID)
, _attrNameTable(MAX_ATTRIBUTE_TYPE_ID)
, _nsNameTable(MAX_NAMESPACE_TYPE_ID)
, _nextUnknownElementId(UNKNOWN_ELEMENT_TYPE_ID)
, _nextUnknownAttrId(UNKNOWN_ATTRIBUTE_TYPE_ID)
, _nextUnknownNsId(UNKNOWN_NAMESPACE_TYPE_ID)
, _attrValueTable( DOC_STRING_HASH_SIZE )
,_idNodeMap(8192)
,_urlImageMap(1024)
,_idAttrId(0)
,_nameAttrId(0)
#if BUILD_LITE!=1
//,_keepData(false)
//,_mapped(false)
#endif
#if BUILD_LITE!=1
,_pagesData(8192)
#endif
{
    // create and add one data buffer
    _ua_stylesheet.setDocument( this );
    // Style tweaks may contain @font-face rule, be sure we notice any change
    _ua_stylesheet.enableFontFaceDeclTracking();
    _stylesheet.setDocument( this );
}

/// Destructor
lxmlDocBase::~lxmlDocBase()
{
}

void lxmlDocBase::onAttributeSet( lUInt16 attrId, lUInt32 valueId, ldomNode * node )
{
    if ( _idAttrId==0 )
        _idAttrId = _attrNameTable.idByName("id");
    if ( _nameAttrId==0 )
        _nameAttrId = _attrNameTable.idByName("name");
    if (attrId == _idAttrId) {
        _idNodeMap.set( valueId, node->getDataIndex() );
    } else if ( attrId==_nameAttrId ) {
        lString32 nodeName = node->getNodeName();
        if (nodeName == "a")
            _idNodeMap.set( valueId, node->getDataIndex() );
    }
}

lUInt16 lxmlDocBase::getNsNameIndex( const lChar32 * name )
{
    const LDOMNameIdMapItem * item = _nsNameTable.findItem( name );
    if (item)
        return item->id;
    _nsNameTable.AddItem( _nextUnknownNsId, lString32(name), NULL );
    return _nextUnknownNsId++;
}

lUInt16 lxmlDocBase::getNsNameIndex( const lChar8 * name )
{
    const LDOMNameIdMapItem * item = _nsNameTable.findItem( name );
    if (item)
        return item->id;
    _nsNameTable.AddItem( _nextUnknownNsId, lString32(name), NULL );
    return _nextUnknownNsId++;
}

lUInt16 lxmlDocBase::getAttrNameIndex( const lChar32 * name )
{
    const LDOMNameIdMapItem * item = _attrNameTable.findItem( name );
    if (item)
        return item->id;
    _attrNameTable.AddItem( _nextUnknownAttrId, lString32(name), NULL );
    return _nextUnknownAttrId++;
}

lUInt16 lxmlDocBase::getAttrNameIndex( const lChar8 * name )
{
    const LDOMNameIdMapItem * item = _attrNameTable.findItem( name );
    if (item)
        return item->id;
    _attrNameTable.AddItem( _nextUnknownAttrId, lString32(name), NULL );
    return _nextUnknownAttrId++;
}

lUInt16 lxmlDocBase::getElementNameIndex( const lChar32 * name )
{
    const LDOMNameIdMapItem * item = _elementNameTable.findItem( name );
    if (item)
        return item->id;
    _elementNameTable.AddItem( _nextUnknownElementId, lString32(name), NULL );
    return _nextUnknownElementId++;
}

lUInt16 lxmlDocBase::findElementNameIndex( const lChar8 * name )
{
    const LDOMNameIdMapItem * item = _elementNameTable.findItem( name );
    if (item)
        return item->id;
    return 0;
}

lUInt16 lxmlDocBase::getElementNameIndex( const lChar8 * name )
{
    const LDOMNameIdMapItem * item = _elementNameTable.findItem( name );
    if (item)
        return item->id;
    _elementNameTable.AddItem( _nextUnknownElementId, lString32(name), NULL );
    return _nextUnknownElementId++;
}

/// create formatted text object with options set
LFormattedText * lxmlDocBase::createFormattedText()
{
    LFormattedText * p = new LFormattedText();
    p->setImageScalingOptions(&_imgScalingOptions);
    p->setSpaceWidthScalePercent(_spaceWidthScalePercent);
    p->setMinSpaceCondensingPercent(_minSpaceCondensingPercent);
    p->setUnusedSpaceThresholdPercent(_unusedSpaceThresholdPercent);
    p->setMaxAddedLetterSpacingPercent(_maxAddedLetterSpacingPercent);
    p->setCJKWidthScalePercent(_cjkWidthScalePercent);
    p->setHighlightOptions(&_highlightOptions);
    return p;
}

/// returns main element (i.e. FictionBook for FB2)
ldomNode * lxmlDocBase::getRootNode()
{
    return getTinyNode(17);
}

ldomDocument::ldomDocument()
: lxmlDocBase(DEF_DOC_DATA_BUFFER_SIZE)
, m_toc(this)
, m_pagemap(this)
#if BUILD_LITE!=1
, _last_docflags(0)
, _page_height(0)
, _page_width(0)
, _screen_height(0)
, _screen_width(0)
, _parsing(false)
, _rendered(false)
, _just_rendered_from_cache(false)
, _toc_from_cache_valid(false)
, _warnings_seen_bitmap(0)
, _doc_rendering_hash(0)
, _rerendering_delayed(false)
, _partial_rerendering_enabled(false)
, _partial_rerenderings_count(0)
, _partial_rerendering_fake_node_style_hash(0)
, _rendered_fragments(16)
, _doc_pages(NULL)
, _partial_footnotes(64)
, _rendering_fragments(8)
, _styled_fragments(16)
, _cr_hints_valid(false)
, _cr_hints_hash(0)
#endif
, lists(100)
, _parsingDocFragmentIdx(-1)
{
    _docIndex = ldomNode::registerDocument(this);
    ldomNode* node = allocTinyElement(NULL, 0, 0);
    node->persist();

    //new ldomElement( this, NULL, 0, 0, 0 );
    //assert( _instanceMapCount==2 );
}

/// Copy constructor - copies ID tables contents
lxmlDocBase::lxmlDocBase( lxmlDocBase & doc )
:    tinyNodeCollection(doc)
,   _elementNameTable(doc._elementNameTable)    // Element Name<->Id map
,   _attrNameTable(doc._attrNameTable)       // Attribute Name<->Id map
,   _nsNameTable(doc._nsNameTable)           // Namespace Name<->Id map
,   _nextUnknownElementId(doc._nextUnknownElementId) // Next Id for unknown element
,   _nextUnknownAttrId(doc._nextUnknownAttrId)    // Next Id for unknown attribute
,   _nextUnknownNsId(doc._nextUnknownNsId)      // Next Id for unknown namespace
    //lvdomStyleCache _styleCache;         // Style cache
,   _attrValueTable(doc._attrValueTable)
,   _idNodeMap(doc._idNodeMap)
,   _urlImageMap(1024)
,   _idAttrId(doc._idAttrId) // Id for "id" attribute name
//,   _docFlags(doc._docFlags)
#if BUILD_LITE!=1
,   _pagesData(8192)
#endif
{
}

/// creates empty document which is ready to be copy target of doc partial contents
ldomDocument::ldomDocument( ldomDocument & doc )
: lxmlDocBase(doc)
, m_toc(this)
, m_pagemap(this)
#if BUILD_LITE!=1
, _def_font(doc._def_font) // default font
, _def_style(doc._def_style)
, _last_docflags(doc._last_docflags)
, _page_height(doc._page_height)
, _page_width(doc._page_width)
, _screen_height(doc._screen_height)
, _screen_width(doc._screen_width)
, _rerendering_delayed(false)
, _partial_rerendering_enabled(false)
, _partial_rerenderings_count(0)
, _partial_rerendering_fake_node_style_hash(0)
, _rendered_fragments(16)
, _doc_pages(NULL)
, _partial_footnotes(64)
, _rendering_fragments(8)
, _styled_fragments(16)
, _cr_hints_valid(false)
, _cr_hints_hash(0)
#endif
, _container(doc._container)
, lists(100)
, _parsingDocFragmentIdx(-1)
{
    _docIndex = ldomNode::registerDocument(this);
}

static void writeNode( LVStream * stream, ldomNode * node, bool treeLayout )
{
    int level = 0;
    if ( treeLayout ) {
        level = node->getNodeLevel();
        for (int i=0; i<level; i++ )
            *stream << "  ";
    }
    if ( node->isText() )
    {
        lString8 txt = node->getText8();
        *stream << txt;
        if ( treeLayout )
            *stream << "\n";
    }
    else if (  node->isElement() )
    {
        lString8 elemName = UnicodeToUtf8(node->getNodeName());
        lString8 elemNsName = UnicodeToUtf8(node->getNodeNsName());
        if (!elemNsName.empty())
            elemName = elemNsName + ":" + elemName;
        if (!elemName.empty())
            *stream << "<" << elemName;
        int i;
        for (i=0; i<(int)node->getAttrCount(); i++)
        {
            const lxmlAttribute * attr = node->getAttribute(i);
            if (attr)
            {
                lString8 attrName( UnicodeToUtf8(node->getDocument()->getAttrName(attr->id)) );
                lString8 nsName( UnicodeToUtf8(node->getDocument()->getNsName(attr->nsid)) );
                lString8 attrValue( UnicodeToUtf8(node->getDocument()->getAttrValue(attr->index)) );
                *stream << " ";
                if ( nsName.length() > 0 )
                    *stream << nsName << ":";
                *stream << attrName << "=\"" << attrValue << "\"";
            }
        }

#if 0
            if (!elemName.empty())
            {
                ldomNode * elem = node;
                lvdomElementFormatRec * fmt = elem->getRenderData();
                css_style_ref_t style = elem->getStyle();
                if ( fmt ) {
                    lvRect rect;
                    elem->getAbsRect( rect );
                    *stream << U" fmt=\"";
                    *stream << U"rm:" << lString32::itoa( (int)elem->getRendMethod() ) << U" ";
                    if ( style.isNull() )
                        *stream << U"style: NULL ";
                    else {
                        *stream << U"disp:" << lString32::itoa( (int)style->display ) << U" ";
                    }
                    *stream << U"y:" << lString32::itoa( (int)fmt->getY() ) << U" ";
                    *stream << U"h:" << lString32::itoa( (int)fmt->getHeight() ) << U" ";
                    *stream << U"ay:" << lString32::itoa( (int)rect.top ) << U" ";
                    *stream << U"ah:" << lString32::itoa( (int)rect.height() ) << U" ";
                    *stream << U"\"";
                }
            }
#endif

        if ( node->getChildCount() == 0 ) {
            if (!elemName.empty())
            {
                if ( elemName[0] == '?' )
                    *stream << "?>";
                else
                    *stream << "/>";
            }
            if ( treeLayout )
                *stream << "\n";
        } else {
            if (!elemName.empty())
                *stream << ">";
            if ( treeLayout )
                *stream << "\n";
            for (i=0; i<(int)node->getChildCount(); i++)
            {
                writeNode( stream, node->getChildNode(i), treeLayout );
            }
            if ( treeLayout ) {
                for (int i=0; i<level; i++ )
                    *stream << "  ";
            }
            if (!elemName.empty())
                *stream << "</" << elemName << ">";
            if ( treeLayout )
                *stream << "\n";
        }
    }
}

// Similar to previous one (with more tweaks), to serialize back <svg> to string
static void writeSVGNode( LVStream * stream, ldomNode * node, bool forward_node_style=true, bool is_top_node=true )
{
    if ( node->isText() ) {
        // When parsing <svg>, as with xml and html, we have decoded html entities.
        // We need to re-encode "&<>" to get proper SVG XML.
        lString32 txt = node->getText();
        // Use a temporary char we're not likely to find in the DOM
        // (see https://en.wikipedia.org/wiki/Specials_(Unicode_block) )
        // for 2-steps '&' replacement (to avoid infinite loop or the
        // need for more complicated code)
        while ( txt.replace( cs32("&"), cs32(U"\xFFFF") ) ) ;
        while ( txt.replace( cs32(U"\xFFFF"), cs32("&amp;") ) ) ;
        while ( txt.replace( cs32("<"), cs32("&lt;") ) ) ;
        while ( txt.replace( cs32(">"), cs32("&gt;") ) ) ;
        *stream << UnicodeToUtf8(txt);
    }
    else if (  node->isElement() ) {
        // When parsing <svg>, we made sure to NOT lowercase elements and attributes names:
        // we will serialize them back as is (ie. <clipPath>, viewBox=...)
        lString8 elemName = UnicodeToUtf8(node->getNodeName());
        if (!elemName.empty()) {
            *stream << "<" << elemName;
        }
        if ( forward_node_style ) {
            // This <svg> node has some style set in the HTML context (ie. via inheritance
            // or via stylesheets, which can target <svg> and its children), and some of
            // these styles are to be inherited and ensured when rendering the <svg> (if
            // not overridden by styles set inside <svg>).
            // We also want to forward any interesting style for inner SVG nodes, which
            // may have been targetted by stylesheets (ie. color, display:none).
            // We only add it if the style is different from its parent, as most of these
            // should be inherited. But if the style has been set with !important, it has
            // not just been inherited, but has been specifically targeted, so forward it
            // even if identical to its parent, so we can override any style set in SVG
            // with style tweaks.
            //
            // The way the LunaSVG parser works (parsing all attributes left to right,
            // handling duplicated attribute names without issue), we can just prepend
            // as a first attribute a style="" carrying our styles! Ours will be overriden
            // by any next real attributes and style= when they carry these properties.
            //
            // Of interest, because we have them and LunaSVG handles them:
            // - font-family, font-size, font-style, font-weight
            //   (and font-variant, but we don't have the original value anymore)
            // - color: used as the reference for "fill/stroke: currentColor"; note that
            //   it does not set the initial color for fill or stroke, which stay black.
            // - white_space: normal/pre
            // - display: none (anything other than "none" means inline for LunaSVG)
            // - visibility: visible/hidden (anything other than "visible" means hidden for LunaSVG)
            //
            // Normally forwarded, but not handle by LunaSVG: text-transform.
            // Not forwarded by Firefox: text-decoration, text-indent, vertical-align.
            // Not tested: overflow
            lString8 svalue;
            css_style_ref_t style = node->getStyle();
            css_style_ref_t pstyle = node->getParentNode()->getStyle();
            // font-size
            if ( is_top_node || !(style->font_size == pstyle->font_size) || style->isImportant(imp_bit_font_size) ) {
                lString8 s;
                if ( style->font_size.type == css_val_em || style->font_size.type == css_val_ex ||
                        style->font_size.type == css_val_ch || style->font_size.type == css_val_percent ) {
                    // font_size.type can't be em/ex/ch/%, it should have been converted to px or screen_px while in setNodeStyle()
                }
                else {
                    // We set the font size in screen pixels, unitless as SVG is fine with
                    s << fmt::decimal( lengthToPx(node, style->font_size, 0, 0) );
                }
                if ( !s.empty() ) {
                    svalue << "font-size: " << s;
                    if ( style->isImportant(imp_bit_font_size) )
                        svalue << " !important";
                    svalue << ";";
                }
            }
            // font-family
            // A font has already been found and set for the node, so use this font name and not the style
            if ( is_top_node || ( node->getFont()->getTypeFace() != node->getParentNode()->getFont()->getTypeFace() )
                             || style->isImportant(imp_bit_font_name) || style->isImportant(imp_bit_font_family) ) {
                lString8 s;
                svalue << "font-family: " << node->getFont()->getTypeFace();
                if ( style->isImportant(imp_bit_font_name) || style->isImportant(imp_bit_font_family) )
                    svalue << " !important";
                svalue << ";";
            }
            // font-style
            if ( is_top_node || !(style->font_style == pstyle->font_style) || style->isImportant(imp_bit_font_style) ) {
                lString8 s;
                if ( style->font_style >= css_fs_italic )
                    s << "italic";
                else if ( !is_top_node || style->isImportant(imp_bit_font_style) )
                    s << "normal"; // not needed on the top <svg> unless !important
                if ( !s.empty() ) {
                    svalue << "font-style: " << s;
                    if ( style->isImportant(imp_bit_font_style) )
                        svalue << " !important";
                    svalue << ";";
                }
            }
            // font-weight
            if ( is_top_node || !(style->font_weight == pstyle->font_weight) || style->isImportant(imp_bit_font_weight) ) {
                lString8 s;
                if ( style->font_weight != css_fw_normal ) {
                    switch ( style->font_weight ) {
                        case css_fw_bold:    s << "bold";    break;
                        case css_fw_bolder:  s << "bolder";  break;
                        case css_fw_lighter: s << "lighter"; break;
                        default:
                            if ( style->font_weight >= 1 && style->font_weight <= 1000 )
                                s << lString8::itoa((int)style->font_weight);
                            else
                                s << "normal";
                            break;
                    }
                }
                else if ( !is_top_node || style->isImportant(imp_bit_font_weight) )
                    s << "normal";
                if ( !s.empty() ) {
                    svalue << "font-weight: " << s;
                    if ( style->isImportant(imp_bit_font_weight) )
                        svalue << " !important";
                    svalue << ";";
                }
            }
            // font-width (stored in tenths of a percent)
            if ( (is_top_node ? style->font_width != css_fwd_normal : style->font_width != pstyle->font_width)
                    || style->isImportant(imp_bit_font_width) ) {
                int tenths = style->font_width ? style->font_width : css_fwd_normal;
                svalue << "font-width: " << lString8::itoa(tenths / 10);
                if ( tenths % 10 )
                    svalue << "." << lString8::itoa(tenths % 10);
                svalue << "%";
                if ( style->isImportant(imp_bit_font_width) )
                    svalue << " !important";
                svalue << ";";
            }
            // color
            if ( is_top_node || !(style->color == pstyle->color) || style->isImportant(imp_bit_color) ) {
                if ( style->color.type == css_val_color ) {
                    lString8 s;
                    if ( ((lUInt32)style->color.value) >> 24 == 0xFF ) { // fully transparent
                        s = "none";
                    }
                    else {
                        // LunaSVG doesn't handle 4-components colors
                        lUInt32 color = style->color.value & 0x00FFFFFF;
                        s << "#";
                        for ( int i=5; i>=0; i-- ) {
                            s << toHexDigit((color >> (4*i) ) & 0x0f);
                        }
                    }
                    svalue << "color: " << s;
                    bool is_color_important = style->isImportant(imp_bit_color);
                    if ( is_color_important )
                        svalue << " !important";
                    svalue << ";";
                    if ( is_color_important && (node->getNodeId() == el_text || node->getNodeId() == el_tspan
                                                                             || node->getNodeId() == el_textPath) ) {
                        // "color:" has no real effect in SVG, so if this color was set
                        // with !important, also have it used for "fill:" (but not "stroke:"
                        // which would make text shapes bolder - stroke default is "none")
                        // on <text> and <tspan>.
                        svalue << " fill: currentColor !important;";
                    }
                }
            }
            // white-space
            if ( is_top_node || !(style->white_space == pstyle->white_space) || style->isImportant(imp_bit_white_space) ) {
                lString8 s;
                if ( style->white_space >= css_ws_pre )
                    s << "pre";
                else if ( !is_top_node || style->isImportant(imp_bit_white_space) )
                    s << "normal";
                if ( !s.empty() ) {
                    svalue << "white-space: " << s;
                    if ( style->isImportant(imp_bit_white_space) )
                        svalue << " !important";
                    svalue << ";";
                }
            }
            // display
            if ( is_top_node || !(style->display == pstyle->display) || style->isImportant(imp_bit_display) ) {
                if ( style->display == css_d_none ) {
                    svalue << "display: none";
                    if ( style->isImportant(imp_bit_display) )
                        svalue << " !important";
                    svalue << ";";
                }
            }
            // visibility
            if ( is_top_node || !(style->visibility == pstyle->visibility) || style->isImportant(imp_bit_visibility) ) {
                lString8 s;
                if ( style->visibility >= css_v_hidden )
                    s << "hidden";
                else if ( !is_top_node || style->isImportant(imp_bit_visibility) )
                    s << "visible";
                if ( !s.empty() ) {
                    svalue << "visibility: " << s;
                    if ( style->isImportant(imp_bit_visibility) )
                        svalue << " !important";
                    svalue << ";";
                }
            }
            // done
            if ( !svalue.empty() ) {
                *stream << " ";
                *stream << "style=\"" << svalue << "\"";
            }
            // Also forward inherited lang= for the top node
            if ( is_top_node ) {
                TextLangCfg * lang_cfg = TextLangMan::getTextLangCfg( node );
                *stream << " lang=\"" << UnicodeToUtf8(lang_cfg->getLangTag()) << "\"";
            }
        }
        for (int i=0; i<(int)node->getAttrCount(); i++) {
            const lxmlAttribute * attr = node->getAttribute(i);
            if (attr) {
                lString8 attrName( UnicodeToUtf8(node->getDocument()->getAttrName(attr->id)) );
                lString8 attrValue( UnicodeToUtf8(node->getDocument()->getAttrValue(attr->index)) );
                *stream << " ";
                if ( attrName == "space" && node->getDocument()->getNsName(attr->nsid) == U"xml" )
                    *stream << "xml:"; // explicitely only expected as xml:space=
                *stream << attrName << "=\"" << attrValue << "\"";
            }
        }
        if ( node->getChildCount() == 0 ) {
            if (!elemName.empty()) {
                if ( elemName[0] == '?' )
                    *stream << "?>";
                else
                    *stream << "/>";
            }
        } else {
            if (!elemName.empty())
                *stream << ">";
            for (int i=0; i<(int)node->getChildCount(); i++) {
                writeSVGNode( stream, node->getChildNode(i), forward_node_style, false);
            }
            if (!elemName.empty())
                *stream << "</" << elemName << ">";
        }
    }
}


// Extended version of previous function for displaying selection HTML, with tunable output
#define WRITENODEEX_TEXT_HYPHENATE               0x0001 ///< add soft-hyphens where hyphenation is allowed
#define WRITENODEEX_TEXT_MARK_NODE_BOUNDARIES    0x0002 ///< mark start and end of text nodes (useful when indented)
#define WRITENODEEX_TEXT_SHOW_UNICODE_CODEPOINT  0x0004 ///< show unicode codepoint after char
#define WRITENODEEX_TEXT_UNESCAPED               0x0008 ///< let &, < and > unescaped in text nodes (makes HTML invalid)
#define WRITENODEEX_INDENT_NEWLINE               0x0010 ///< indent newlines according to node level
#define WRITENODEEX_NEWLINE_BLOCK_NODES          0x0020 ///< start only nodes rendered as block/final on a new line,
                                                        ///  so inline elements and text nodes are stuck together
#define WRITENODEEX_NEWLINE_ALL_NODES            0x0040 ///< start all nodes on a new line
#define WRITENODEEX_UNUSED_1                     0x0080 ///<
#define WRITENODEEX_NB_SKIPPED_CHARS             0x0100 ///< show number of skipped chars in text nodes: (...43...)
#define WRITENODEEX_NB_SKIPPED_NODES             0x0200 ///< show number of skipped sibling nodes: [...17...]
#define WRITENODEEX_SHOW_REND_METHOD             0x0400 ///< show rendering method at end of tag (<div ~F> =Final, <b ~i>=Inline...)
#define WRITENODEEX_SHOW_MISC_INFO               0x0800 ///< show additional info (depend on context)
#define WRITENODEEX_ADD_UPPER_DIR_LANG_ATTR      0x1000 ///< add dir= and lang= grabbed from upper nodes
#define WRITENODEEX_GET_CSS_FILES                0x2000 ///< ensure css files that apply to initial node are returned
                                                        ///  in &cssFiles (needed when not starting from root node)
#define WRITENODEEX_INCLUDE_STYLESHEET_ELEMENT   0x4000 ///< includes crengine <stylesheet> element in HTML
                                                        ///  (not done if outside of sub-tree)
#define WRITENODEEX_EXTRA_OFFSETS_SELECTORS      0x8000 ///< fill extra_stream with offset in stream / CSS selectors for met elements


#define WNEFLAG(x) ( wflags & WRITENODEEX_##x )

static void addAtImportCssFiles(ldomDocument * document, lString32 cssFile, lString32Collection & cssFiles); // defined just below writeNodeEx()

static void writeNodeEx( LVStream * stream, ldomNode * node, lString32Collection & cssFiles, LVStream * extra_stream, int wflags=0,
    ldomXPointerEx startXP=ldomXPointerEx(), ldomXPointerEx endXP=ldomXPointerEx(), int indentBaseLevel=-1,
    ldomXPointerEx * currentXP=NULL, const ldomXPointerEx * startNodeXP=NULL, const ldomXPointerEx * endNodeXP=NULL)
{
    bool isStartNode = false;
    bool isEndNode = false;
    bool isAfterStart = false;
    bool isBeforeEnd = false;
    bool containsStart = false;
    bool containsEnd = false;
    // We used to recompute ldomXPointerEx(node, 0) at each recursive
    // step, but that can be expensive on huge flat DOMs because it has
    // to rebuild the node path from parent/sibling indexes. It is
    // cheaper to compute the initial xpointer once, then update it
    // while descending/ascending recursion. These locals back the
    // optional XPointer parameters during that recursion.
    ldomXPointerEx currentXPBacking;
    ldomXPointerEx startNodeXPBacking;
    ldomXPointerEx endNodeXPBacking;

    if ( !startXP.isNull() && !endXP.isNull() ) {
        if ( !currentXP ) {
            // Initial call: compute these once
            currentXPBacking = ldomXPointerEx(node, 0);
            currentXP = &currentXPBacking;
            // Use start/end with offset=0 for node comparisons, but keep the
            // original XPointers for text slicing below.
            startNodeXPBacking = ldomXPointerEx( startXP );
            startNodeXPBacking.setOffset(0);
            startNodeXP = &startNodeXPBacking;
            endNodeXPBacking = ldomXPointerEx( endXP );
            endNodeXPBacking.setOffset(0);
            endNodeXP = &endNodeXPBacking;
        }
        int cmpStart = currentXP->compare( *startNodeXP );
        int cmpEnd = currentXP->compare( *endNodeXP );
        isStartNode = cmpStart == 0;
        isEndNode = cmpEnd == 0;
        isAfterStart = cmpStart >= 0;
        isBeforeEnd = cmpEnd <= 0;
        containsStart = currentXP->isPathPrefixOf( *startNodeXP );
        containsEnd = currentXP->isPathPrefixOf( *endNodeXP );
    }
    else {
        // Whole subtree: no comparison and no XPointer maintenance needed
        containsStart = true;
        containsEnd = true;
        isAfterStart = true;
        isBeforeEnd = true;
        // but not isStartNode nor isEndNode: no actual start/end boundary node
    }

    bool isInitialNode = false;
    lString32 initialDirAttribute = lString32::empty_str;
    lString32 initialLangAttribute = lString32::empty_str;
    if (indentBaseLevel < 0) { // initial call (recursive ones will have it >=0)
        indentBaseLevel = node->getNodeLevel();
        isInitialNode = true;
        if ( WNEFLAG(ADD_UPPER_DIR_LANG_ATTR) && !node->isRoot() ) {
            // Grab any dir="rtl" and lang="ar_AA" attributes from some parent node
            if ( !node->hasAttribute( attr_dir ) ) {
                ldomNode *pnode = node->getParentNode();
                for ( ; pnode && !pnode->isNull() && !pnode->isRoot(); pnode = pnode->getParentNode() ) {
                    if ( pnode->hasAttribute(attr_dir) ) {
                        initialDirAttribute = pnode->getAttributeValue(attr_dir);
                        break;
                    }
                }
            }
            if ( !node->hasAttribute( attr_lang ) ) {
                ldomNode *pnode = node->getParentNode();
                for ( ; pnode && !pnode->isNull() && !pnode->isRoot(); pnode = pnode->getParentNode() ) {
                    if ( pnode->hasAttribute(attr_lang) ) {
                        initialLangAttribute = pnode->getAttributeValue(attr_lang);
                        break;
                    }
                }
            }
        }
    }
    int level = node->getNodeLevel();
    if ( node->isText() && isAfterStart && isBeforeEnd ) {
        bool doNewLine =  WNEFLAG(NEWLINE_ALL_NODES);
        bool doIndent = doNewLine && WNEFLAG(INDENT_NEWLINE);
        lString32 txt = node->getText();
        lString8 prefix = lString8::empty_str;
        lString8 suffix = lString8::empty_str;

        if ( isEndNode ) {
            // show the number of chars not written after selection "(...n...)"
            int nodeLength = endXP.getText().length();
            int endOffset = endXP.getOffset();
            if (endOffset < nodeLength) {
                txt = txt.substr(0, endOffset);
                if ( WNEFLAG(NB_SKIPPED_CHARS) )
                    suffix << "(…" << lString8().appendDecimal(nodeLength-endOffset) << "…)";
            }
        }
        if ( WNEFLAG(TEXT_MARK_NODE_BOUNDARIES) ) {
            // We use non-ordinary chars to mark start and end of text
            // node, which can help noticing spaces at start or end
            // when NEWLINE_ALL_NODES and INDENT_NEWLINE are used.
            // Some candidates chars are:
            //   Greyish, discreet, but may be confused with parenthesis:
            //     prefix << "⟨"; // U+27E8 Mathematical Left Angle Bracket
            //     suffix << "⟩"; // U+27E9 Mathematical Right Angle Bracket
            //   Greyish, a bit less discreet, but won't be confused with any other casual char:
            //     prefix << "⟪"; // U+27EA Mathematical Left Double Angle Bracket
            //     suffix << "⟫"; // U+27EB Mathematical Right Double Angle Bracket
            //   A bit too dark, but won't be confused with any other casual char:
            //     prefix << "⎛"; // U+239B Left Parenthesis Upper Hook
            //     suffix << "⎠"; // U+23A0 Right Parenthesis Lower Hook (may have too much leading space)
            prefix << "⟪"; // U+27EA Mathematical Left Double Angle Bracket
            suffix << "⟫"; // U+27EB Mathematical Right Double Angle Bracket
        }
        if ( isStartNode ) {
            // show the number of chars not written before selection "(...n...)"
            int offset = startXP.getOffset();
            if (offset > 0) {
                txt = txt.substr(offset);
                if ( WNEFLAG(NB_SKIPPED_CHARS) )
                    prefix << "(…" << lString8().appendDecimal(offset) << "…)";
            }
            if ( WNEFLAG(NB_SKIPPED_NODES) ) {
                // show the number of sibling nodes not written before selection "[...n..]"
                int nbIgnoredPrecedingSiblings = node->getNodeIndex();
                if (nbIgnoredPrecedingSiblings) {
                    if (doIndent)
                        for ( int i=indentBaseLevel; i<level; i++ )
                            *stream << "  ";
                    *stream << "[…" << lString8().appendDecimal(nbIgnoredPrecedingSiblings) << "…]";
                    if (doNewLine)
                        *stream << "\n";
                }
            }
        }
        if (doIndent)
            for ( int i=indentBaseLevel; i<level; i++ )
                *stream << "  ";
        if ( ! WNEFLAG(TEXT_UNESCAPED) ) {
            // Use a temporary char we're not likely to find in the DOM
            // (see https://en.wikipedia.org/wiki/Specials_(Unicode_block) )
            // for 2-steps '&' replacement (to avoid infinite loop or the
            // need for more complicated code)
            while ( txt.replace( cs32("&"), cs32(U"\xFFFF") ) ) ;
            while ( txt.replace( cs32(U"\xFFFF"), cs32("&amp;") ) ) ;
            while ( txt.replace( cs32("<"), cs32("&lt;") ) ) ;
            while ( txt.replace( cs32(">"), cs32("&gt;") ) ) ;
        }
        #define HYPH_MIN_WORD_LEN_TO_HYPHENATE 4
        #define HYPH_MAX_WORD_SIZE 64
        // (No hyphenation if we are showing unicode codepoint)
        if ( WNEFLAG(TEXT_SHOW_UNICODE_CODEPOINT) ) {
            *stream << prefix;
            for ( int i=0; i<txt.length(); i++ )
                *stream << UnicodeToUtf8(txt.substr(i, 1)) << "⟨U+" << lString8().appendHex(txt[i]) << "⟩";
            *stream << suffix;
        }
        else if ( WNEFLAG(TEXT_HYPHENATE) && HyphMan::isEnabled() && txt.length() >= HYPH_MIN_WORD_LEN_TO_HYPHENATE ) {
            // Add soft-hyphens where TextLangMan/HyphMan (with the user or language current
            // hyphenation settings) say hyphenation is allowed.
            // (Fetching the lang_cfg for each text node is not really cheap, but
            // it's easier than having to pass it to each writeNodeEx())
            lString32 hyphenated_text = TextLangMan::getTextLangCfg(node)->softHyphenateText(txt, false);
            *stream << prefix << UnicodeToUtf8(hyphenated_text) << suffix;
        }
        else {
            *stream << prefix << UnicodeToUtf8(txt) << suffix;
        }
        if (doNewLine)
            *stream << "\n";
        if ( isEndNode && WNEFLAG(NB_SKIPPED_NODES) ) {
            // show the number of sibling nodes not written after selection "[...n..]"
            ldomNode * parent = node->getParentNode();
            int nbIgnoredFollowingSiblings = parent ? (parent->getChildCount() - 1 - node->getNodeIndex()) : 0;
            if (nbIgnoredFollowingSiblings) {
                if (doIndent)
                    for ( int i=indentBaseLevel; i<level; i++ )
                        *stream << "  ";
                *stream << "[…" << lString8().appendDecimal(nbIgnoredFollowingSiblings) << "…]";
                if (doNewLine)
                    *stream << "\n";
            }
        }
    }
    else if ( node->isElement() ) {
        lString8 elemName = UnicodeToUtf8(node->getNodeName());
        lString8 elemNsName = UnicodeToUtf8(node->getNodeNsName());
        // Write elements that are between start and end, but also those that
        // are parents of start and end nodes
        bool toWrite = (isAfterStart && isBeforeEnd) || containsStart || containsEnd;
        bool isStylesheetTag = false;
        if ( node->getNodeId() == el_stylesheet ) {
            toWrite = false;
            if ( WNEFLAG(INCLUDE_STYLESHEET_ELEMENT) ) {
                // We may meet a <stylesheet> tag that is not between startXP and endXP and
                // does not contain any of them, but its parent (body or DocFragment) does.
                // Write it if requested, as it's useful when inspecting HTML.
                toWrite = true;
                isStylesheetTag = true; // for specific parsing and writting
            }
        }
        if ( ! toWrite )
            return;

        // In case we're called (when debugging) while styles have been reset,
        // avoid crash on stuff like isBoxingInlineBox()/isFloatingBox() that
        // do check styles
        bool has_styles_set = !node->getStyle().isNull();

        bool doNewLineBeforeStartTag = false;
        bool doNewLineAfterStartTag = false;
        bool doNewLineBeforeEndTag = false; // always stays false, newline done by child elements
        bool doNewLineAfterEndTag = false;
        bool doIndentBeforeStartTag = false;
        bool doIndentBeforeEndTag = false;
        // Specific for floats and inline-blocks among inlines inside final, that
        // we want to show on their own lines:
        bool doNewlineBeforeIndentBeforeStartTag = false;
        bool doIndentAfterNewLineAfterEndTag = false;
        bool doIndentOneLevelLessAfterNewLineAfterEndTag = false;
        if ( WNEFLAG(NEWLINE_ALL_NODES) ) {
            doNewLineBeforeStartTag = true;
            doNewLineAfterStartTag = true;
            // doNewLineBeforeEndTag = false; // done by child elements
            doNewLineAfterEndTag = true;
            doIndentBeforeStartTag = WNEFLAG(INDENT_NEWLINE);
            doIndentBeforeEndTag = WNEFLAG(INDENT_NEWLINE);
        }
        else if ( WNEFLAG(NEWLINE_BLOCK_NODES) ) {
            // We consider block elements according to crengine decision for their
            // rendering method, which gives us a visual hint of it.
            lvdom_element_render_method rm = node->getRendMethod();
            // Text and inline nodes stay stuck together, but not all others
            if (rm == erm_invisible) {
                // We don't know how invisible nodes would be displayed if
                // they were visible. Make the invisible tree like inline
                // among finals, so they don't take too much height.
                if (node->getParentNode()) {
                    rm = node->getParentNode()->getRendMethod();
                    if (rm == erm_invisible || rm == erm_inline || rm == erm_final)
                        rm = erm_inline;
                    else
                        rm = erm_final;
                }
            }
            if ( rm != erm_inline || (has_styles_set && node->isBoxingInlineBox()) ) {
                doNewLineBeforeStartTag = true;
                doNewLineAfterStartTag = true;
                // doNewLineBeforeEndTag = false; // done by child elements
                doNewLineAfterEndTag = true;
                doIndentBeforeStartTag = WNEFLAG(INDENT_NEWLINE);
                doIndentBeforeEndTag = WNEFLAG(INDENT_NEWLINE);
                if (rm == erm_final) {
                    // Nodes with rend method erm_final contain only text and inline nodes.
                    // We want these erm_final indented, but not their content
                    doNewLineAfterStartTag = false;
                    doIndentBeforeEndTag = false;
                }
                else if (has_styles_set && node->isFloatingBox()) {
                    lvdom_element_render_method prm = node->getParentNode()->getRendMethod();
                    if (prm == erm_final || prm == erm_inline) {
                        doNewlineBeforeIndentBeforeStartTag = true;
                        doIndentAfterNewLineAfterEndTag = WNEFLAG(INDENT_NEWLINE);
                        // If we're the last node in parent collection, indent one level less,
                        // so that next node (the parent) is not at this node level
                        ldomNode * parent = node->getParentNode();
                        if ( parent && (node->getNodeIndex() == parent->getChildCount()-1) )
                            doIndentOneLevelLessAfterNewLineAfterEndTag = true;
                        else if ( parent && (node->getNodeIndex() == parent->getChildCount()-2)
                                         && parent->getChildNode(parent->getChildCount()-1)->isText() )
                            doIndentOneLevelLessAfterNewLineAfterEndTag = true;
                        else if ( containsEnd ) // same if next siblings won't be shown
                            doIndentOneLevelLessAfterNewLineAfterEndTag = true;
                        // But if previous sibling node is a floating or boxing inline node
                        // that have done what we just did, cancel some of what we did
                        if ( parent && node->getNodeIndex() > 0 ) {
                            ldomNode * prevsibling = parent->getChildNode(node->getNodeIndex()-1);
                            if ( prevsibling->isFloatingBox() || prevsibling->isBoxingInlineBox() ) {
                                doNewlineBeforeIndentBeforeStartTag = false;
                                doIndentBeforeStartTag = false;
                            }
                        }
                    }
                }
                else if (has_styles_set && node->isBoxingInlineBox()) {
                    doNewlineBeforeIndentBeforeStartTag = true;
                    doIndentAfterNewLineAfterEndTag = WNEFLAG(INDENT_NEWLINE);
                    // Same as above
                    ldomNode * parent = node->getParentNode();
                    if ( parent && (node->getNodeIndex() == parent->getChildCount()-1) )
                        doIndentOneLevelLessAfterNewLineAfterEndTag = true;
                    else if ( parent && (node->getNodeIndex() == parent->getChildCount()-2)
                                     && parent->getChildNode(parent->getChildCount()-1)->isText() )
                        doIndentOneLevelLessAfterNewLineAfterEndTag = true;
                    else if ( containsEnd )
                        doIndentOneLevelLessAfterNewLineAfterEndTag = true;
                    if ( parent && node->getNodeIndex() > 0 ) {
                        ldomNode * prevsibling = parent->getChildNode(node->getNodeIndex()-1);
                        if ( prevsibling->isFloatingBox() || prevsibling->isBoxingInlineBox() ) {
                            doNewlineBeforeIndentBeforeStartTag = false;
                            doIndentBeforeStartTag = false;
                        }
                    }
                }
            }
        }

        if ( containsStart && WNEFLAG(NB_SKIPPED_NODES) ) {
            // Previous siblings did not contain startXP: show how many they are
            int nbIgnoredPrecedingSiblings = node->getNodeIndex();
            if (nbIgnoredPrecedingSiblings && WNEFLAG(INCLUDE_STYLESHEET_ELEMENT) &&
                    node->getParentNode()->getFirstChild()->isElement() &&
                    node->getParentNode()->getFirstChild()->getNodeId() == el_stylesheet) {
                nbIgnoredPrecedingSiblings--; // we have written the <stylesheet> tag
            }
            if (nbIgnoredPrecedingSiblings) {
                if (doIndentBeforeStartTag)
                    for ( int i=indentBaseLevel; i<level; i++ )
                        *stream << "  ";
                *stream << "[…" << lString8().appendDecimal(nbIgnoredPrecedingSiblings) << "…]";
                if (doNewLineBeforeStartTag)
                    *stream << "\n";
            }
        }
        if (doNewlineBeforeIndentBeforeStartTag)
            *stream << "\n";
        if (doIndentBeforeStartTag)
            for ( int i=indentBaseLevel; i<level; i++ )
                *stream << "  ";
        if ( elemName.empty() ) {
            // should not happen (except for the root node, that we might have skipped)
            elemName = node->isRoot() ? lString8("RootNode") : (elemNsName + "???");
        }
        if ( !elemNsName.empty() )
            elemName = elemNsName + ":" + elemName;
        if ( WNEFLAG(EXTRA_OFFSETS_SELECTORS) ) {
            *extra_stream << lString8().appendDecimal(stream->GetPos());
            *extra_stream << "\t" << lString8().appendDecimal(level);
            *extra_stream << "\t" << lString8().appendDecimal(node->getDataIndex());
            *extra_stream << "\t" << elemName;
        }
        *stream << "<" << elemName;
        if ( isInitialNode ) {
            // Add any dir="rtl" and lang="ar_AA" attributes grabbed from some parent node
            if ( !initialDirAttribute.empty() ) {
                *stream << " dir=\"" << UnicodeToUtf8(initialDirAttribute) << "\"";
            }
            if ( !initialLangAttribute.empty() ) {
                *stream << " lang=\"" << UnicodeToUtf8(initialLangAttribute) << "\"";
            }
        }
        for ( int i=0; i<(int)node->getAttrCount(); i++ ) {
            const lxmlAttribute * attr = node->getAttribute(i);
            if (attr) {
                lString8 attrName( UnicodeToUtf8(node->getDocument()->getAttrName(attr->id)) );
                lString8 nsName( UnicodeToUtf8(node->getDocument()->getNsName(attr->nsid)) );
                lString8 attrValue( UnicodeToUtf8(node->getDocument()->getAttrValue(attr->index)) );
                if ( WNEFLAG(SHOW_MISC_INFO) && has_styles_set ) {
                    if ( node->getNodeId() == el_pseudoElem && (attr->id == attr_Before || attr->id == attr_After) ) {
                        // Show the rendered content as the otherwise empty Before/After attribute value
                        if ( WNEFLAG(TEXT_SHOW_UNICODE_CODEPOINT) ) {
                            lString32 content = get_applied_content_property(node);
                            attrValue.empty();
                            for ( int i=0; i<content.length(); i++ ) {
                                attrValue << UnicodeToUtf8(content.substr(i, 1)) << "⟨U+" << lString8().appendHex(content[i]) << "⟩";
                            }
                        }
                        else {
                            attrValue = UnicodeToUtf8(get_applied_content_property(node));
                        }
                    }
                }
                *stream << " ";
                if ( nsName.length() > 0 )
                    *stream << nsName << ":";
                *stream << attrName;
                if ( !attrValue.empty() ) { // don't show ="" if empty
                    *stream << "=\""; // (attrValue is used as-is for selectors below)
                    for ( int j=0; j<attrValue.length(); j++ ) {
                        char c = attrValue[j];
                        if ( WNEFLAG(TEXT_UNESCAPED) ) stream->Write(&c, 1, NULL);
                        else if ( c == '&' ) *stream << "&amp;";
                        else if ( c == '<' ) *stream << "&lt;";
                        else if ( c == '>' ) *stream << "&gt;";
                        else if ( c == '"' ) *stream << "&quot;";
                        else stream->Write(&c, 1, NULL);
                    }
                    *stream << "\"";
                }
                if ( attrName == "StyleSheet" ) { // gather linked css files
                    lString32 cssFile = node->getDocument()->getAttrValue(attr->index);
                    if (!cssFiles.contains(cssFile)) {
                        cssFiles.add(cssFile);
                        addAtImportCssFiles(node->getDocument(), cssFile, cssFiles);
                    }
                }
                if ( WNEFLAG(EXTRA_OFFSETS_SELECTORS) ) {
                    if ( attrName == "class" ) {
                        if ( attrValue[attrValue.length()-1] == ' ' ) {
                            // we have appended a space when there was some inner space, meaning
                            // this class attribute contains multiple class names.
                            lString8Collection classes(attrValue, cs8(" "));
                            for (int i=0; i < classes.length(); i++) {
                                if ( !classes[i].empty() )
                                    *extra_stream << "\t." << classes[i];
                            }
                        }
                        else {
                            *extra_stream << "\t." << attrValue;
                        }
                    }
                    else {
                        // Ignoring an attribute or its value is left to frontend.
                        // But we don't want to mess the extra_stream specific format
                        // with a multilines attribute value: replace \n with a space.
                        *extra_stream << "\t[" << attrName << "=" << attrValue.replace('\n', ' ') << "]";
                    }
                }
            }
        }
        if ( WNEFLAG(SHOW_REND_METHOD) ) {
            // For cloneNode, also show the element name of the source node
            if ( node->getNodeId() == el_cloneNode && !node->hasAttribute(attr_T) ) {
                *stream << " " << UnicodeToUtf8(node->getCloneNodeSource()->getNodeName());
            }
            *stream << " ~";
            switch ( node->getRendMethod() ) {
                case erm_invisible:          *stream << "X";     break;
                case erm_killed:             *stream << "K";     break;
                case erm_block:              *stream << "B";     break;
                case erm_final:              *stream << "F";     break;
                case erm_inline:             *stream << "i";     break;
                case erm_table:              *stream << "T";     break;
                case erm_table_row_group:    *stream << "TRG";   break;
                case erm_table_header_group: *stream << "THG";   break;
                case erm_table_footer_group: *stream << "TFG";   break;
                case erm_table_row:          *stream << "TR";    break;
                case erm_table_column_group: *stream << "TCG";   break;
                case erm_table_column:       *stream << "TC";    break;
                default:                     *stream << "?";     break;
            }
        }
        if ( WNEFLAG(EXTRA_OFFSETS_SELECTORS) ) {
            *extra_stream << "\n";
        }
        if ( node->getChildCount() == 0 ) {
            if ( elemName[0] == '?' )
                *stream << "?>";
            else
                *stream << "/>";
        }
        else {
            *stream << ">";
            if (doNewLineAfterStartTag)
                *stream << "\n";
            if ( ! isStylesheetTag ) {
                for ( int i=0; i<(int)node->getChildCount(); i++ ) {
                    bool moved = currentXP ? currentXP->child(i) : false;
                    writeNodeEx( stream, node->getChildNode(i), cssFiles, extra_stream, wflags, startXP, endXP, indentBaseLevel,
                        currentXP, startNodeXP, endNodeXP );
                    if ( moved )
                        currentXP->parent();
                }
            }
            else {
                // We need to parse the stylesheet tag text to extract css files path.
                // We write its content without indentation and add \n at start and
                // end for readability.
                lString8 txt = node->getText8();
                if ( txt.firstChar() != '\n' )
                    *stream << "\n";
                *stream << txt;
                if ( txt.lastChar() != '\n' )
                    *stream << "\n";
                // Parse @import'ed files to gather linked css files (we don't really need to
                // do recursive parsing of @import, which are very rare, we just want to get
                // the 2nd++ linked css files that were put there by crengine).
                const char * s = txt.c_str();
                while (true) {
                    lString8 import_file;
                    if ( ! LVProcessStyleSheetImport( s, import_file, node->getDocument() ) ) {
                        break;
                    }
                    lString32 cssFile = LVCombinePaths( node->getAttributeValue(attr_href), Utf8ToUnicode(import_file) );
                    if ( !cssFile.empty() && !cssFiles.contains(cssFile) ) {
                        cssFiles.add(cssFile);
                        addAtImportCssFiles(node->getDocument(), cssFile, cssFiles);
                    }
                }
            }
            if (doNewLineBeforeEndTag)
                *stream << "\n";
            if (doIndentBeforeEndTag)
                for ( int i=indentBaseLevel; i<level; i++ )
                    *stream << "  ";
            *stream << "</" << elemName << ">";
            if ( WNEFLAG(TEXT_HYPHENATE) ) {
                // Additional minor formatting tweaks for when this is going to be fed
                // to some other renderer, which is usually when we request HYPHENATE.
                if ( has_styles_set && node->getStyle()->display == css_d_run_in ) {
                    // For FB2 footnotes, add a space between the number and text,
                    // as none might be present in the source. If there were some,
                    // the other renderer will probably collapse them.
                    *stream << " ";
                }
            }
        }
        if ( WNEFLAG(EXTRA_OFFSETS_SELECTORS) ) {
            *extra_stream << lString8().appendDecimal(stream->GetPos());
            *extra_stream << "\t" << lString8().appendDecimal(level);
            *extra_stream << "\n";
        }
        if (doNewLineAfterEndTag)
            *stream << "\n";
        if (doIndentAfterNewLineAfterEndTag) {
            int ilevel = doIndentOneLevelLessAfterNewLineAfterEndTag ? level-1 : level;
            for ( int i=indentBaseLevel; i<ilevel; i++ )
                *stream << "  ";
        }
        if ( containsEnd && WNEFLAG(NB_SKIPPED_NODES) ) {
            // Next siblings will not contain endXP and won't be written: show how many they are
            ldomNode * parent = node->getParentNode();
            int nbIgnoredFollowingSiblings = parent ? (parent->getChildCount() - 1 - node->getNodeIndex()) : 0;
            if (nbIgnoredFollowingSiblings) {
                if (doIndentBeforeEndTag)
                    for ( int i=indentBaseLevel; i<level; i++ )
                        *stream << "  ";
                *stream << "[…" << lString8().appendDecimal(nbIgnoredFollowingSiblings) << "…]";
                if (doNewLineAfterEndTag)
                    *stream << "\n";
            }
        }
        if ( isInitialNode && cssFiles.length()==0 && WNEFLAG(GET_CSS_FILES) && !node->isRoot() ) {
            // We have gathered CSS files as we walked the DOM, which we usually
            // do from the root node if we want CSS files.
            // In case we started from an inner node, and we are requested for
            // CSS files - but we have none - walk the DOM back to gather them.
            ldomNode *pnode = node->getParentNode();
            for ( ; pnode && !pnode->isNull() && !pnode->isRoot(); pnode = pnode->getParentNode() ) {
                if ( pnode->getNodeId() == el_DocFragment || pnode->getNodeId() == el_body ) {
                    // The CSS file in StyleSheet="" attribute was the first one seen by
                    // crengine, so add it first to cssFiles
                    if (pnode->hasAttribute(attr_StyleSheet) ) {
                        lString32 cssFile = pnode->getAttributeValue(attr_StyleSheet);
                        if (!cssFiles.contains(cssFile)) {
                            cssFiles.add(cssFile);
                            addAtImportCssFiles(node->getDocument(), cssFile, cssFiles);
                        }
                    }
                    // And then the CSS files in @import in the <stylesheet> element
                    if ( pnode->getChildCount() > 0 ) {
                        ldomNode *styleNode = pnode->getFirstChild();
                        if ( styleNode && styleNode->getNodeId()==el_stylesheet ) {
                            // Do as done above
                            lString8 txt = pnode->getText8();
                            const char * s = txt.c_str();
                            while (true) {
                                lString8 import_file;
                                if ( ! LVProcessStyleSheetImport( s, import_file, node->getDocument() ) ) {
                                    break;
                                }
                                lString32 cssFile = LVCombinePaths( pnode->getAttributeValue(attr_href), Utf8ToUnicode(import_file) );
                                if ( !cssFile.empty() && !cssFiles.contains(cssFile) ) {
                                    cssFiles.add(cssFile);
                                    addAtImportCssFiles(node->getDocument(), cssFile, cssFiles);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

static void addAtImportCssFiles(ldomDocument * document, lString32 cssFile, lString32Collection & cssFiles) {
    lString32 codeBase = cssFile;
    LVExtractLastPathElement(codeBase);
    LVContainerRef container = document->getContainer();
    if ( container.isNull() )
        return;
    LVStreamRef stream = container->OpenStream(cssFile.c_str(), LVOM_READ);
    if ( stream.isNull() )
        stream = container->OpenStream(DecodeHTMLUrlString(cssFile).c_str(), LVOM_READ);
    if ( stream.isNull() )
        return;
    lvsize_t size = stream->GetSize();
    if ( size == 0 )
        return;
    lUInt8 * buf = (lUInt8 *)malloc(size+1);
    if ( !buf )
        return;
    lvsize_t bytesRead = 0;
    stream->Read(buf, size, &bytesRead );
    if ( bytesRead!=size ) {
        free(buf);
        return;
    }
    buf[size] = 0;
    const char * s = (const char *)buf;
    while (true) {
        lString8 import_file;
        if ( !LVProcessStyleSheetImport( s, import_file, document ) ) {
            break;
        }
        cssFile = LVCombinePaths( codeBase, Utf8ToUnicode(import_file) );
        if ( !cssFile.empty() && !cssFiles.contains(cssFile) ) {
            cssFiles.add(cssFile);
        }
    }
    free(buf);
}

bool ldomDocument::saveToStream( LVStreamRef stream, const char *, bool treeLayout )
{
    //CRLog::trace("ldomDocument::saveToStream()");
    if (!stream || !getRootNode()->getChildCount())
        return false;

    *stream.get() << UnicodeToLocal(cs32(U"\xFEFF"));
    writeNode( stream.get(), getRootNode(), treeLayout );
    return true;
}

void ldomDocument::printWarning(const char * msg, int warning_id) {
    // Provide a warning_id from 1 to 32 to have this warning emited only once
    // Provide 0 to have it printed it every time
    lUInt32 warning_bit = 0;
    if ( warning_id > 0 && warning_id <= 32 ) {
        warning_bit = 1 << (warning_id-1);
    }
    if ( !( warning_bit & _warnings_seen_bitmap) ) {
        printf("CRE WARNING: %s\n", msg);
        _warnings_seen_bitmap |= warning_bit;
    }
}

ldomDocument::~ldomDocument()
{
#if BUILD_LITE!=1
    updateMap(); // NOLINT: Call to virtual function during destruction
    // Our cache of LFormattedTextRefs may have some with a non-null LVFontRef
    // keeping alive some font instances (eg. for initial-letter).
    // Drop them before unregistering document fonts.
    clearRendBlockCache();
#endif
    _def_font.Clear();
    _fonts.clear();
    fontMan->UnregisterDocumentFonts(_docIndex);
    ldomNode::unregisterDocument(this);
}

#if BUILD_LITE!=1

class LVImportStylesheetParser
{
public:
    LVImportStylesheetParser(ldomDocument *document) :
        _document(document), _nestingLevel(0)
    {
    }

    ~LVImportStylesheetParser()
    {
        _inProgress.clear();
    }

    bool Parse(lString32 cssFile, LVStyleSheet &dest)
    {
        bool ret = false;
        if ( cssFile.empty() )
            return ret;

        StyleSheetCache &cache = _document->getStyleSheetCache();
        LVStyleSheet *cached = cache.get(cssFile);
        if (cached) {
            dest.merge(*cached);
            // Replay @font-face registrations with the current DocFragment's index.
            // On a cache miss the registrations happened directly during parsing;
            // on a cache hit we must re-register so each DocFragment that links
            // the same CSS file gets its own scoped copy of the font.
            const LVArray<LVStyleSheet::LVFontFaceDecl> & decls = cached->getFontFaceDecls();
            for (int i = 0; i < decls.length(); i++) {
                _document->registerFontFace(decls[i].url, decls[i].face, decls[i].weight, decls[i].width, decls[i].italic, decls[i].isLocal);
            }
            return true;
        }

        LVStyleSheet *styleSheet = new LVStyleSheet(_document);
        // This is the object that will be stored in StyleSheetCache below, so
        // it (and anything merged into it from its own @import chain) needs
        // to remember its @font-face decls for replay on future cache hits.
        styleSheet->enableFontFaceDeclTracking();
        lString32 codeBase = cssFile;
        LVExtractLastPathElement(codeBase);
        LVContainerRef container = _document->getContainer();
        if (!container.isNull()) {
            LVStreamRef cssStream = container->OpenStream(cssFile.c_str(), LVOM_READ);
            if (cssStream.isNull())
                cssStream = container->OpenStream(DecodeHTMLUrlString(cssFile).c_str(), LVOM_READ);
            if (!cssStream.isNull()) {
                lString32 css;
                css << LVReadTextFile(cssStream);
                int offset = _inProgress.add(cssFile);
                ret = Parse(codeBase, css, *styleSheet) || ret;
                _inProgress.erase(offset, 1);
            }
        }

        dest.merge(*styleSheet);
        cache.set(cssFile, styleSheet);
        return ret;
    }

    bool Parse(lString32 codeBase, lString32 css, LVStyleSheet &dest)
    {
        bool ret = false;
        if ( css.empty() )
            return ret;
        lString8 css8 = UnicodeToUtf8(css);
        const char * s = css8.c_str();

        _nestingLevel += 1;
        while (_nestingLevel < 11) { //arbitrary limit
            lString8 import_file;

            if ( LVProcessStyleSheetImport( s, import_file, _document ) ) {
                lString32 importFilename = LVCombinePaths( codeBase, Utf8ToUnicode(import_file) );
                if ( !importFilename.empty() && !_inProgress.contains(importFilename) ) {
                    ret = Parse(importFilename, dest) || ret;
                }
            } else {
                break;
            }
        }
        _nestingLevel -= 1;
        return (dest.parse(s, false, codeBase) || ret);
    }

    // Logic similar to the above ones
    void gatherNodeMatchingRulesets(lString32 cssFile, ldomNode * node, lString8Collection & matches) {
        if ( cssFile.empty() )
            return;
        lString32 codeBase = cssFile;
        LVExtractLastPathElement(codeBase);
        LVContainerRef container = _document->getContainer();
        if (!container.isNull()) {
            LVStreamRef cssStream = container->OpenStream(cssFile.c_str(), LVOM_READ);
            if (cssStream.isNull())
                cssStream = container->OpenStream(DecodeHTMLUrlString(cssFile).c_str(), LVOM_READ);
            if (!cssStream.isNull()) {
                lString32 css;
                css << LVReadTextFile(cssStream);
                int offset = _inProgress.add(cssFile);
                gatherNodeMatchingRulesets(codeBase, css, UnicodeToUtf8(cssFile), node, matches);
                _inProgress.erase(offset, 1);
            }
        }
    }
    void gatherNodeMatchingRulesets(lString32 codeBase, lString32 css, lString8 sourceInfo, ldomNode * node, lString8Collection & matches) {
        if ( css.empty() )
            return;
        lString8 css8 = UnicodeToUtf8(css);
        const char * s = css8.c_str();
        _nestingLevel += 1;
        while (_nestingLevel < 11) { //arbitrary limit
            lString8 import_file;
            if ( LVProcessStyleSheetImport( s, import_file, _document ) ) {
                lString32 importFilename = LVCombinePaths( codeBase, Utf8ToUnicode(import_file) );
                if ( !importFilename.empty() && !_inProgress.contains(importFilename) ) {
                    gatherNodeMatchingRulesets(importFilename, node, matches);
                }
            } else {
                break;
            }
        }
        _nestingLevel -= 1;
        // Add the source filename as a CSS comment, even if there will be no match,
        // so we know we looked into it.
        lString8 source_info;
        source_info << "/* --- in " << sourceInfo << ": --- */";
        matches.add(source_info);
        LVStyleSheet styleSheet(_document);
        styleSheet.gatherNodeMatchingRulesets(node, s, false, matches);
    }

private:
    ldomDocument  *_document;
    lString32Collection _inProgress;
    int _nestingLevel;
};

/// renders (formats) document in memory
bool ldomDocument::setRenderProps( int width, int dy, bool /*showCover*/, int /*y0*/, font_ref_t def_font, int def_interline_space, CRPropRef props )
{
    // Note: def_interline_space is no more used here
    bool changed = false;
    // Don't clear this cache of LFormattedText if
    // render props don't change.
    //   _renderedBlockCache.clear();
    changed = _imgScalingOptions.update(props, def_font->getSize()) || changed;

    // We define here the style of the root node.
    css_style_ref_t s( new css_style_rec_t );
    // We have now all the default initial values of the properties for any style.
    // Tweak some (mostly all those inherited by default) for the root node, so
    // these values will be inherited by all children node styles if not specified
    // in a stylesheet.
    // All those not updated here keep their default initial value (from lvstyles.h).
    s->display = css_d_block;
    s->white_space = css_ws_normal;
    s->text_align = css_ta_start;
    s->text_align_last = css_ta_auto;
    s->text_decoration = css_td_none;
    s->text_transform = css_tt_none;
    s->hyphenate = css_hyph_auto;
    s->color = css_length_t(css_val_color, props->getColorDef(PROP_FONT_COLOR, 0x000000));
    // The initial background color drawing is ensured by our DrawBuf - so the root node can get,
    // as per specs, the default value of (css_val_color, CSS_COLOR_TRANSPARENT)
    // s->background_color = css_length_t(css_val_unspecified, props->getColorDef(PROP_BACKGROUND_COLOR, 0xFFFFFF));
    s->list_style_type = css_lst_disc;
    s->list_style_position = css_lsp_outside;
    s->font_family = def_font->getFontFamily();
    s->font_size = css_length_t(css_val_screen_px, def_font->getSize()); // we use screen_px, as we got the real font size from FontManager
    s->font_name = def_font->getTypeFace();
    s->font_weight = 400;
    s->font_width = css_fwd_normal;
    s->font_style = css_fs_normal;
    s->font_features = css_length_t(css_val_unspecified, 0);
    s->font_optical_sizing = css_fos_auto; // CSS initial value; enables opsz auto-injection
    s->text_indent = css_length_t(css_val_screen_px, 0);
    s->line_height = css_length_t(css_val_unspecified, css_generic_normal); // line-height: normal
    s->letter_spacing = css_length_t(css_val_unspecified, css_generic_normal); // letter-spacing: normal
    s->border_collapse = css_border_c_separate;
    s->border_spacing[0] = css_length_t(css_val_screen_px, 0);
    s->border_spacing[1] = css_length_t(css_val_screen_px, 0);
    s->orphans = css_orphans_widows_1; // default to allow orphans and widows (CSS per-specs defaults to 2)
    s->widows = css_orphans_widows_1;
    s->direction = css_dir_inherit; // dir= attributes have precedence: we don't set any via styles
    s->visibility = css_v_visible;
    s->line_break = css_lb_auto;
    s->word_break = css_wb_normal;
    s->caption_side = css_cs_top;
    s->ruby_position = css_rp_alternate;
    s->cr_hint = css_length_t(css_val_unspecified, CSS_CR_HINT_NONE);

    //lUInt32 defStyleHash = (((_ua_stylesheet.getHash() * 31) + calcHash(_def_style))*31 + calcHash(_def_font));
    //defStyleHash = defStyleHash * 31 + getDocFlags();
    if ( _last_docflags != getDocFlags() ) {
        CRLog::trace("ldomDocument::setRenderProps() - doc flags changed");
        _last_docflags = getDocFlags();
        changed = true;
    }
    if ( calcHash(_def_style) != calcHash(s) ) {
        CRLog::trace("ldomDocument::setRenderProps() - style is changed");
        _def_style = s;
        changed = true;
    }
    if ( calcHash(_def_font) != calcHash(def_font)) {
        CRLog::trace("ldomDocument::setRenderProps() - font is changed");
        _def_font = def_font;
        changed = true;
    }
    if ( _page_height != dy && dy > 0 ) {
        CRLog::trace("ldomDocument::setRenderProps() - page height is changed");
        _page_height = dy;
        changed = true;
    }
    if ( _page_width != width && width > 0 ) {
        CRLog::trace("ldomDocument::setRenderProps() - page width is changed");
        _page_width = width;
        changed = true;
    }
//    {
//        lUInt32 styleHash = calcStyleHash();
//        styleHash = styleHash * 31 + calcGlobalSettingsHash();
//        CRLog::debug("Style hash before set root style: %x", styleHash);
//    }
//    getRootNode()->setFont( _def_font );
//    getRootNode()->setStyle( _def_style );
//    {
//        lUInt32 styleHash = calcStyleHash();
//        styleHash = styleHash * 31 + calcGlobalSettingsHash();
//        CRLog::debug("Style hash after set root style: %x", styleHash);
//    }
    return changed;
}

void tinyNodeCollection::dropStyles()
{
    _styles.clear(-1);
    _fonts.clear(-1);
    resetNodeNumberingProps();

    int count = ((_elemCount+TNC_PART_LEN-1) >> TNC_PART_SHIFT);
    for ( int i=0; i<count; i++ ) {
        int offs = i*TNC_PART_LEN;
        int sz = TNC_PART_LEN;
        if ( offs + sz > _elemCount+1 ) {
            sz = _elemCount+1 - offs;
        }
        ldomNode * buf = _elemList[i];
        for ( int j=0; j<sz; j++ ) {
            if ( buf[j].isElement() ) {
                setNodeStyleIndex( buf[j]._handle._dataIndex, 0 );
                setNodeFontIndex( buf[j]._handle._dataIndex, 0 );
            }
        }
    }
    _nodeStyleHash = 0;
}

int tinyNodeCollection::calcFinalBlocks()
{
    int cnt = 0;
    int count = ((_elemCount+TNC_PART_LEN-1) >> TNC_PART_SHIFT);
    for ( int i=0; i<count; i++ ) {
        int offs = i*TNC_PART_LEN;
        int sz = TNC_PART_LEN;
        if ( offs + sz > _elemCount+1 ) {
            sz = _elemCount+1 - offs;
        }
        ldomNode * buf = _elemList[i];
        for ( int j=0; j<sz; j++ ) {
            if ( buf[j].isElement() ) {
                int rm = buf[j].getRendMethod();
                if ( rm==erm_final )
                    cnt++;
            }
        }
    }
    return cnt;
}

// This is mostly only useful for FB2 stylesheet, as we no more set
// anything in _docStylesheetFileName
void ldomDocument::applyDocumentStyleSheet()
{
    if ( !getDocFlag(DOC_FLAG_ENABLE_INTERNAL_STYLES) ) {
        CRLog::trace("applyDocumentStyleSheet() : DOC_FLAG_ENABLE_INTERNAL_STYLES is disabled");
        return;
    }
    if ( !_docStylesheetFileName.empty() ) {
        if ( getContainer().isNull() )
            return;
        if ( parseStyleSheet(_docStylesheetFileName) ) {
            CRLog::debug("applyDocumentStyleSheet() : Using document stylesheet from link/stylesheet from %s",
                         LCSTR(_docStylesheetFileName));
        }
    } else {
        ldomXPointer ss = createXPointer(cs32("/FictionBook/stylesheet"));
        if ( !ss.isNull() ) {
            lString32 css = ss.getText('\n');
            if ( !css.empty() ) {
                CRLog::debug("applyDocumentStyleSheet() : Using internal FB2 document stylesheet:\n%s", LCSTR(css));
                _stylesheet.parse(LCSTR(css));
            } else {
                CRLog::trace("applyDocumentStyleSheet() : stylesheet under /FictionBook/stylesheet is empty");
            }
        } else {
            CRLog::trace("applyDocumentStyleSheet() : No internal FB2 stylesheet found under /FictionBook/stylesheet");
        }
    }
}

bool ldomDocument::parseStyleSheet(lString32 codeBase, lString32 css)
{
    LVImportStylesheetParser parser(this);
    return parser.Parse(codeBase, css, _stylesheet);
}

bool ldomDocument::parseStyleSheet(lString32 cssFile)
{
    LVImportStylesheetParser parser(this);
    return parser.Parse(cssFile, _stylesheet);
}

// Support for partial rerendering
bool ldomDocument::canBePartiallyRerendered() {
    // We only support documents with DocFragments (epub, chm), as we need a single set of concatenated
    // siblings to be able to do individual partial rerenderings without too much complexity.
    // FB2 unfortunately have 1 main <body> (containing <section>, that would each be interesting
    // to render partially) and up to 2 other <body> for footnotes (where each <section> contains
    // a single footnote). This DOM layout doesn't allow for easy rerendering.
    // For other formats like HTML, we wouldn't know what elements to use as fragments.
    if ( !hasCacheFile() ) {
        // If no cache file, we won't be able to render in background
        // and reload from the cache file quickly.
        return false;
    }
    ldomNode * node = getRootNode()->getChildNode(0);
    if ( node ) {
        // We need at least 2 <DocFragment> for partial rerenderings to have some benefit
        if ( node->getChildCount() >= 2 && node->getChildNode(0)->getNodeId() == el_DocFragment ) {
            return true;
            // Note: it may happen that the first DocFragment holds only a cover image, and
            // a second the full book content, which makes partial rerendering quite useless,
            // but this and similar ugly cases are hard to detect...
        }
    }
    return false;
}

bool ldomDocument::enablePartialRerendering( bool enable ) {
    if ( enable && !_partial_rerendering_enabled && canBePartiallyRerendered() && _rendered ) {
        // This needs to be called after the document has been fully rendered once.
        _partial_rerendering_enabled = true;
        // Remember _nodeStyleHash as it was before enabling partial rendering, and keep using it.
        // If no rendering setting has changed (no partial rerendering needed), ldomDocument::render()
        // won't have done setCacheFileStale(false) and we can still save a valid cache with the DOM
        // and the initial full rendering infos.
        _partial_rerendering_fake_node_style_hash = _nodeStyleHash;
        // Assume a full rendering has been done and no rerendering is needed at this point: update
        // hashes and compute our reference _doc_rendering_hash for things already rendered:
        updateRenderContext();
        _cr_hints_valid = true;
        // Set all _rendered_fragments hash to be our current full rendering hash
        ldomNode * node = getRootNode()->getChildNode(0);
        int nb_docfragments = node->getChildCount();
        for (int idx = 0; idx < nb_docfragments; idx++) {
            ldomNode * docfragment = node->getChildNode(idx);
            _rendered_fragments.set(docfragment->getDataIndex(), _doc_rendering_hash);
                // (We use the node DataIndex and not idx, in case we later are able
                // to use other kind of fragments, possibly not siblings.)
        }
    }
    else if ( !enable && _partial_rerendering_enabled ) {
        bool did_some_partial_rerenderings = _partial_rerenderings_count > 0;
        _partial_rerendering_enabled = false;
        _partial_rerendering_fake_node_style_hash = 0;
        _partial_rerenderings_count = 0;
        _rerendering_delayed = false;
        _rendered_fragments.clear();
        _styled_fragments.clear();
        _partial_footnotes.clear();
        _nodeStyleHash = 0; // have it recomputed
        if ( did_some_partial_rerenderings ) {
            // Some partial rerenderings did happen: the rendering info
            // are inconsistent, a full rerendering is needed.
            // Be sure the next checkRenderContext() fails, so a full rererendering is done:
            _hdr.render_style_hash = 0;
            // Disabling can't fail, so the return value would always be false, stating
            // it is disabled, which is a bit useless.
            // Have a returned value of true means a full rerendering is needed,
            // so frontends can provoke it.
            return true;
        }
    }
    return _partial_rerendering_enabled;
}

static ldomNode * getDocFragmentOf( ldomNode * node ) {
    while ( node && !node->isRoot() ) {
        if ( node->isElement() && node->getNodeId() == el_DocFragment )
            return node;
        node = node->getParentNode();
    }
    return NULL;
}

// Outermost node in 'fragment' enclosing 'target' with -cr-hint: footnote-inpage, or (if target
// is inside an -cr-hint: extend-footnote-inpage block) the preceding footnote-inpage block it
// extends. 'any_rend_method' also includes nodes that were inline or hidden in the previous rendering.
static ldomNode * getFootNoteNodeOf( ldomNode * target, ldomNode * fragment, bool any_rend_method=false ) {
    ldomNode * fnode = NULL;
    for ( ldomNode * n = target; n && n != fragment && !n->isRoot(); n = n->getParentNode() ) {
        if ( !n->isElement() )
            continue;
        if ( !any_rend_method && ( n->getRendMethod() == erm_inline || n->getRendMethod() == erm_invisible ) )
            continue;
        css_style_ref_t ts = n->getStyle();
        if ( ts.isNull() )
            continue;
        if ( STYLE_HAS_CR_HINT(ts, FOOTNOTE_INPAGE) ) {
            fnode = n;
        }
        else if ( STYLE_HAS_CR_HINT(ts, EXTEND_FOOTNOTE_INPAGE)
                  && BLOCK_RENDERING(target->getDocument()->getRenderBlockRenderingFlags(), ENHANCED) ) {
            for ( ldomNode * prev = n->getUnboxedPrevSibling(true); prev; prev = prev->getUnboxedPrevSibling(true) ) {
                css_style_ref_t ps = prev->getStyle();
                if ( ps.isNull() )
                    break;
                if ( STYLE_HAS_CR_HINT(ps, FOOTNOTE_INPAGE) ) {
                    if ( any_rend_method || ( prev->getRendMethod() != erm_inline && prev->getRendMethod() != erm_invisible ) )
                        fnode = prev;
                    break;
                }
                if ( !STYLE_HAS_CR_HINT(ps, EXTEND_FOOTNOTE_INPAGE) )
                    break;
            }
        }
        // Footnotes in (or being) a table cell are not shown in-page, even by a full rendering
        if ( ts->display == css_d_table_cell )
            fnode = NULL;
    }
    return fnode;
}

static ldomNode * findNodeById( ldomDocument * doc, const lChar32 * id ) {
    lUInt32 idx = doc->findAttrValueIndex( id ); // (not getElementById(), which adds unknown ids)
    return idx != (lUInt32)-1 ? doc->getNodeById( idx ) : NULL;
}

// Whether 'fnode' is extended by a following block (-cr-hint: extend-footnote-inpage)
static bool hasFootNoteExtension( ldomNode * fnode ) {
    ldomNode * next = fnode->getUnboxedNextSibling(true);
    if ( !next )
        return false;
    css_style_ref_t style = next->getStyle();
    return !style.isNull() && STYLE_HAS_CR_HINT(style, EXTEND_FOOTNOTE_INPAGE)
                           && !STYLE_HAS_CR_HINT(style, FOOTNOTE_INPAGE);
}

static ldomNode * getHrefTarget( ldomDocument * doc, ldomNode * a ) {
    lString32 href = a->getAttributeValue(LXML_NS_ANY, attr_href);
    if ( href.length() < 2 || href.firstChar() != '#' )
        return NULL;
    css_style_ref_t style = a->getStyle();
    if ( !style.isNull() && STYLE_HAS_CR_HINT(style, NOTEREF_IGNORE) )
        return NULL;
    return findNodeById( doc, href.c_str() + 1 );
}

// Calls fn(a) for each <a href> element inside 'top'
template <typename Fn> static void forEachLink( ldomNode * node, Fn & fn ) {
    if ( node->getNodeId() == el_a && node->hasAttribute(LXML_NS_ANY, attr_href) )
        fn( node );
    for ( int i=0; i < (int)node->getChildCount(); i++ ) {
        ldomNode * child = node->getChildNode(i);
        if ( child->isElement() )
            forEachLink( child, fn );
    }
}

// Save lines of footnotes met while rendering, relative to their node. With 'wanted'
// (layoutFootNotes()), save only those: others may have been laid out without extensions.
void ldomDocument::savePartialFootNotes( LVRendPageContext & context, LVHashTable<lUInt32, bool> * wanted ) {
    LVHashTable<lString32, LVFootNoteRef>::iterator it = context.getFootNotes().forwardIterator();
    LVHashTable<lString32, LVFootNoteRef>::pair * p;
    while ( (p = it.next()) ) {
        LVFootNote * note = p->value.get();
        if ( !note || note->empty() )
            continue; // a link to a footnote whose content was not met here
        ldomNode * target = findNodeById( this, p->key.c_str() );
        ldomNode * fnode = target ? getFootNoteNodeOf( target, getDocFragmentOf(target) ) : NULL;
        if ( !fnode )
            continue;
        if ( wanted && !wanted->get( fnode->getDataIndex() ) )
            continue;
        lvRect rc;
        fnode->getAbsRect( rc );
        PartialFootNote * pfn = _partial_footnotes.get( fnode->getDataIndex() );
        if ( !pfn ) {
            pfn = new PartialFootNote();
            _partial_footnotes.set( fnode->getDataIndex(), pfn );
        }
        lvRect parent_rc;
        fnode->getParentNode()->getAbsRect( parent_rc );
        pfn->parent_x = parent_rc.left;
        pfn->laid_out_alone = wanted != NULL;
        if ( !pfn->ids.contains( p->key ) )
            pfn->ids.add( p->key );
        pfn->lines.clear();
        pfn->link_ids.clear();
        pfn->link_lines.clear();
        for ( int i=0; i < note->length(); i++ ) {
            LVRendLineInfo * line = note->getLine(i);
            PartialFootNote::Line l = { line->getStart() - rc.top, line->getHeight(), line->getFlags() & ~(RN_SPLIT_FOOT_LINK) };
            pfn->lines.add( l );
            // Keep its links: the footnotes they target are shown with it (nested footnotes)
            LVFootNoteList * links = line->getLinks();
            for ( int k=0; links && k < links->length(); k++ ) {
                pfn->link_ids.add( links->get(k)->getId() );
                pfn->link_lines.add( i );
            }
        }
    }
}

// Give the footnotes linked from this DocFragment, but located in other DocFragments,
// their content (saved by savePartialFootNotes()).
void ldomDocument::addPartialFootNotes( LVRendPageContext & context, ldomNode * fragment ) {
    context.setFootNotesOnly();
    LVHashTable<lUInt32, bool> seen( 64 );
    // Add the footnotes linked from those added too (nested footnotes), until no new one
    for (;;) {
        // Gather them first, as adding a footnote updates what we iterate
        LVArray<lUInt32> fnodes;
        LVHashTable<lString32, LVFootNoteRef>::iterator it = context.getFootNotes().forwardIterator();
        LVHashTable<lString32, LVFootNoteRef>::pair * p;
        while ( (p = it.next()) ) {
            LVFootNote * note = p->value.get();
            if ( !note || note->isActual() || !note->empty() )
                continue; // its content was met here
            ldomNode * target = findNodeById( this, p->key.c_str() );
            ldomNode * target_frag = target ? getDocFragmentOf( target ) : NULL;
            if ( !target_frag || target_frag == fragment )
                continue;
            ldomNode * fnode = getFootNoteNodeOf( target, target_frag );
            if ( !fnode || seen.get( fnode->getDataIndex() ) )
                continue;
            seen.set( fnode->getDataIndex(), true );
            fnodes.add( fnode->getDataIndex() );
        }
        if ( fnodes.length() == 0 )
            break;
        for ( int i=0; i < fnodes.length(); i++ ) {
            PartialFootNote * pfn = _partial_footnotes.get( fnodes[i] );
            if ( !pfn )
                continue;
            // (With all its ids, so it is shown only once if more than one is linked from a page)
            context.enterFootNote( pfn->ids, false, fnodes[i] );
            int k = 0;
            for ( int l=0; l < pfn->lines.length(); l++ ) {
                PartialFootNote::Line & line = pfn->lines[l];
                context.AddLine( line.start, line.start + line.height, line.flags );
                for ( ; k < pfn->link_lines.length() && pfn->link_lines[k] == l; k++ )
                    context.addLink( pfn->link_ids[k] );
            }
            context.leaveFootNote();
        }
    }
}

// Style a DocFragment once per rendering (before looking for in-page footnotes in it, as a
// style change may add or remove some).
void ldomDocument::styleFragment( ldomNode * fragment ) {
    lUInt32 idx = fragment->getDataIndex();
    if ( _styled_fragments.get( idx ) == _doc_rendering_hash || _rendered_fragments.get( idx ) == _doc_rendering_hash )
        return; // (rendered: by the full rendering, or partialRender() has styled it first)
    _renderedBlockCache.clear();
    _stylesheet.push();
    // applyDocumentStyleSheet(); // not needed (should only do something on FB2)
    fragment->initNodeStyleRecursive(NULL); // (no callback)
    _styleSheetCache.clear();
    _stylesheet.pop();
    _styled_fragments.set( idx, _doc_rendering_hash );
}

// Whether something of this node may be drawn along the footnotes inside it: a list item marker,
// a border or a background (not from the body: in-page footnotes are drawn without it)
static bool hasDecorations( ldomNode * node ) {
    css_style_ref_t style = node->getStyle();
    if ( style.isNull() )
        return false;
    if ( style->display == css_d_list_item_block )
        return true;
    for ( int i=0; i < 4; i++ ) {
        if ( measureBorder( node, i ) > 0 )
            return true;
    }
    if ( node->getNodeId() == el_body )
        return false;
    // (If not css_val_color, it is "currentcolor", see DrawDocument())
    lUInt32 bg_color = style->background_color.type == css_val_color ? style->background_color.value : style->color.value;
    if ( !IS_COLOR_FULLY_TRANSPARENT(bg_color) )
        return true;
    if ( !style->background_image.empty() )
        return true;
    return false;
}

// Whether 'node' or any descendant introduces a float or initial-letter that could overflow into siblings
static bool hasFlowExclusion( ldomNode * node ) {
    css_style_ref_t style = node->getStyle();
    if ( !style.isNull() && ( style->float_ > css_f_none || style->initial_letter.value != css_generic_normal ) )
        return true;
    for ( int i=0; i < (int)node->getChildCount(); i++ ) {
        ldomNode * child = node->getChildNode(i);
        if ( child->isElement() && hasFlowExclusion( child ) )
            return true;
    }
    return false;
}

// Mark unneeded footnotes (and their extensions) to skip. Returns false if the fragment must be
// rendered whole (floats/initial-letters that may affect following footnotes, or decorated ancestors):
// stops at the first such node, as 'skipped' is then dropped and the whole DocFragment rendered.
static bool markSkippedFootNotes( ldomNode * node, LVHashTable<lUInt32, bool> & wanted,
                                  LVHashTable<lUInt32, bool> & skipped ) {
    for ( int i=0; i < (int)node->getChildCount(); i++ ) {
        ldomNode * child = node->getChildNode(i);
        lUInt32 idx = child->getDataIndex();
        if ( !child->isElement() )
            continue;
        css_style_ref_t style = child->getStyle();
        bool is_fn = !style.isNull() && STYLE_HAS_CR_HINT(style, FOOTNOTE_INPAGE);
        bool is_ext = !style.isNull() && STYLE_HAS_CR_HINT(style, EXTEND_FOOTNOTE_INPAGE);
        if ( is_fn && wanted.get( idx ) )
            continue; // a footnote we need
        if ( (is_fn || is_ext) && !wanted.get( idx ) ) {
            // Only skip previous blocks (others may be inline, where the hint is ignored, or newly block)
            lUInt32 rm = child->getRendMethod();
            if ( rm == erm_block || rm == erm_final || rm == erm_table ) {
                // Don't skip if a float or initial-letter inside it could overflow into following footnotes
                if ( hasFlowExclusion( child ) )
                    return false;
                skipped.set( idx, true );
                continue;
            }
        }
        if ( !style.isNull() && ( style->float_ > css_f_none
                                  || style->initial_letter.value != css_generic_normal
                                  || ( wanted.get( idx ) && hasDecorations( child ) ) ) )
            return false;
        if ( !markSkippedFootNotes( child, wanted, skipped ) )
            return false;
    }
    return true;
}

// Lay out 'fragment' skipping unneeded footnotes to save the lines of 'targets' without
// updating its pages. Returns false (doing nothing) if 'fragment' must be rendered whole.
bool ldomDocument::layoutFootNotes( ldomNode * fragment, LVArray<ldomNode *> & targets ) {
    if ( !BLOCK_RENDERING(getRenderBlockRenderingFlags(), ENHANCED) )
        return false; // with legacy rendering, laying out table cells changes their styles
    if ( hasDecorations( fragment ) )
        return false; // fragment background/border would be omitted when drawing footnotes alone
    LVHashTable<lUInt32, bool> wanted( 64 );  // link targets and their ancestors
    LVHashTable<lUInt32, bool> skipped( 64 ); // the footnotes not laid out
    for ( int i=0; i < targets.length(); i++ ) {
        if ( getDocFragmentOf( targets[i] ) != fragment )
            continue;
        ldomNode * fnode = getFootNoteNodeOf( targets[i], fragment, true );
        if ( fnode && hasFootNoteExtension( fnode ) )
            return false; // render whole fragment when a wanted footnote is extended
        for ( ldomNode * n = targets[i]; n != fragment; n = n->getParentNode() )
            wanted.set( n->getDataIndex(), true );
    }
    // (Styled by prepareLinkedFootNotes(), but still with the previous rendering methods)
    if ( !markSkippedFootNotes( fragment, wanted, skipped ) )
        return false;
    // Backup of this DocFragment's position, overwritten by the layout below
    lvdomElementFormatRec saved_rect = RenderRectAccessor( fragment );

    _renderedBlockCache.clear();
    fragment->initNodeRendMethodRecursive( &skipped );
    LVRendPageList pages; // (not used, but needed for footnotes to be handled)
    LVRendPageContext context( &pages, _page_height, _def_font->getSize() );
    // Lay out at parent's absolute y so getAbsRect() (used by renderTable()) matches flow y.
    lvRect parent_rc;
    fragment->getParentNode()->getAbsRect( parent_rc );
    renderBlockElement( context, fragment, 0, parent_rc.top, _page_width, _partial_rerendering_usable_left_overflow,
                        _partial_rerendering_usable_right_overflow, REND_DIRECTION_UNSET, NULL,
                        getRenderBlockRenderingFlags(), parent_rc.top, false, &skipped );
    _renderedBlockCache.clear();
    savePartialFootNotes( context, &wanted );

    // Restore this DocFragment's position so its current pages still map to it and trigger rendering.
    fragment->setRenderData( saved_rect );
    return true;
}

// Lay out linked in-page footnotes in other DocFragments before rendering 'fragment' (as
// rerendering an earlier one shifts it). Returns false if a target fragment is currently rendering.
bool ldomDocument::prepareLinkedFootNotes( ldomNode * fragment ) {
    if ( !getDocFlag(DOC_FLAG_ENABLE_FOOTNOTES) )
        return true;
    bool complete = true;
    LVArray<ldomNode *> targets;
    LVArray<ldomNode *> frags; // holding these targets
    // Footnotes linked from these are shown with them (nested footnotes): follow each once
    LVArray<ldomNode *> fnodes_to_follow;
    LVHashTable<lUInt32, bool> followed( 64 );
    auto handleLink = [&]( ldomNode * a ) {
        ldomNode * target = getHrefTarget( this, a );
        ldomNode * target_frag = target ? getDocFragmentOf( target ) : NULL;
        if ( !target_frag || target_frag == fragment )
            return;
        if ( target == target_frag )
            return; // a link to a whole file (ie. from a ToC): not a footnote, no need to style it
        if ( _cr_hints_valid && !getFootNoteNodeOf( target, target_frag, true ) )
            return; // not a footnote (ie. a link back to a chapter): no need to style its DocFragment
        styleFragment( target_frag ); // (once per rendering)
        ldomNode * fnode = getFootNoteNodeOf( target, target_frag, true );
        if ( !fnode )
            return;
        if ( !followed.get( fnode->getDataIndex() ) ) {
            followed.set( fnode->getDataIndex(), true );
            fnodes_to_follow.add( fnode );
        }
        if ( _partial_footnotes.get( fnode->getDataIndex() ) )
            return;
        if ( _rendering_fragments.get(target_frag->getDataIndex()) ) {
            complete = false; // its footnotes are saved only once it is rendered
            return;
        }
        if ( _rendered_fragments.get(target_frag->getDataIndex()) == _doc_rendering_hash )
            return; // already rerendered: its footnotes have been saved
        targets.add( target );
        if ( frags.indexOf(target_frag) < 0 )
            frags.add( target_frag );
    };
    forEachLink( fragment, handleLink );
    for ( int i=0; i < fnodes_to_follow.length(); i++ ) // (grows as we go)
        forEachLink( fnodes_to_follow[i], handleLink );
    // (Fully render the others last, as this may render more of these DocFragments)
    LVArray<ldomNode *> whole_frags;
    for ( int i=0; i < frags.length(); i++ ) {
        if ( !layoutFootNotes( frags[i], targets ) )
            whole_frags.add( frags[i] );
    }
    for ( int i=0; i < whole_frags.length(); i++ )
        partialRender( whole_frags[i] );
    return complete;
}

ldomNode * ldomDocument::getFootNoteDrawPosition( lUInt32 node_index, int start, int & doc_x, int & doc_y ) {
    ldomNode * fnode = getTinyNode( node_index );
    if ( !fnode || !fnode->isElement() )
        return NULL;
    ldomNode * frag = getDocFragmentOf( fnode );
    if ( frag && _rendered_fragments.get(frag->getDataIndex()) != _doc_rendering_hash ) {
        PartialFootNote * pfn = _partial_footnotes.get( node_index );
        if ( !pfn )
            return NULL; // rendering settings just changed: this page is to be replaced
        if ( pfn->laid_out_alone ) {
            // Its DocFragment is not rerendered: draw only its node
            RenderRectAccessor fmt( fnode );
            doc_x = pfn->parent_x;
            doc_y = -( start + fmt.getY() );
            return fnode;
        }
        // Rendered, but to be rendered again (some of its own footnotes were missing): drawing from
        // the root renders it right away, and drawPageTo() then stops, so Draw() redraws the page.
    }
    // Draw it from where it is in the document
    lvRect rc;
    fnode->getAbsRect( rc );
    doc_x = 0;
    doc_y = -( rc.top + start );
    return getRootNode();
}

bool ldomDocument::partialRenderAt( int y ) {
    if ( !_partial_rerendering_enabled )
        return false;
    // The last DocFragment starting above y: y may be at its bottom, or between it and the next
    // one (collapsed margins), or past the last one; the first one if none
    ldomNode * frag = NULL;
    ldomNode * body = getRootNode()->getChildCount() > 0 ? getRootNode()->getChildNode(0) : NULL;
    int nb = body && body->isElement() ? body->getChildCount() : 0;
    for ( int i=0; i < nb; i++ ) {
        ldomNode * child = body->getChildNode(i);
        if ( !child->isElement() || child->getNodeId() != el_DocFragment )
            continue;
        lvRect rc;
        child->getAbsRect( rc );
        if ( frag && rc.top >= y )
            break;
        frag = child;
    }
    return frag ? partialRender( frag ) : false;
}

bool ldomDocument::partialRender( ldomNode * node ) {
    // printf("partialRender %x? %x != %x)\n", node->getDataIndex(), _rendered_fragments.get(node->getDataIndex()), _doc_rendering_hash);
    if ( _rendered_fragments.get(node->getDataIndex()) == _doc_rendering_hash ) {
        // Already partially rendered for the current _doc_rendering_hash
        return false;
    }
    // Style it first, so its links are followed with the current styles (once per rendering)
    styleFragment( node );
    _rendered_fragments.set(node->getDataIndex(), _doc_rendering_hash);

    // Have the DocFragments holding in-page footnotes linked from this one rerendered
    // first, so we can show these footnotes in our pages.
    _rendering_fragments.set( node->getDataIndex(), true );
    bool footnotes_complete = prepareLinkedFootNotes( node );

    // As the reference absolute y (start of the height section what we'll be replacing),
    // we use the previous DocFragment bottom. DocFragments can be separated by some
    // vertical space, which are the collapsed margins made from the previous DocFragment's
    // last child and this DocFragment's first child. We can't compute that accurately
    // when partially rendering, not knowing how much the previous DocFragment (that
    // we are not rerendering) contributed to it.
    // Assume that all the spacing was contributed by the collapsed top margins
    // of the DocFragment we are rerendering (which should be sane if a page
    // break happened between these 2 DocFragment, as the collapsed bottom margin
    // would be ignored).
    int base_y;     // reference absolute y
    int base_rel_y; // Docfragment y relative to its container (rootnode>body) top
    lvRect orig_rc;
    node->getAbsRect(orig_rc); // Original absolute rectangle this DocFragment occupies

    if ( node->getNodeIndex() > 0 ) { // Not the first DocFragment
        ldomNode * parent = node->getParentNode();
        ldomNode * prev_sibling = parent->getChildNode(node->getNodeIndex() - 1);
        lvRect prev_rc;
        prev_sibling->getAbsRect(prev_rc);
        base_y = prev_rc.bottom;
        RenderRectAccessor psfmt( prev_sibling );
        base_rel_y = psfmt.getY() + psfmt.getHeight();
    }
    else { // First DocFragment
        base_y = 0;
        if ( orig_rc.top > 0 ) {
            // orig_rc.top can only be positive (due to some collapsed margin that
            // has been ensured by shifting this DocFragment's parent's top down)
            // the first time we fully rendered the document.
            // At the end of this first partial rerendering, we will have put the
            // top margin inside the DocFrament, and orig_rc.top will become 0
            // by having a negative relative y so it is positionned a bit outside
            // of its parent (we don't want to touch the parent's top, as all
            // other DocFragments are positionned relative to it).
            base_rel_y = -orig_rc.top;
        }
        else {
            // top is 0, either because there were originally no top margin, or
            // because we already did some partial rerendering and we had to put
            // the top margin inside it: just fetch back what we previously set
            // it to (which will be 0 if originally no top margin).
            RenderRectAccessor fmt( node );
            base_rel_y = fmt.getY();
        }
    }

    // Init the rendering methods of this DocFragment and its content (styled by styleFragment()).
    // This clears the positions of its nodes: not before getting orig_rc.
    _renderedBlockCache.clear();
    node->initNodeRendMethodRecursive();

    // Render this DocFragment, and build a new pages list (as if this DocFrament was a standalone document)
    _renderedBlockCache.reduceSize(1); // Reduce size to save some checking and trashing time
    LVRendPageList newpages;
    LVRendPageContext context( &newpages, _page_height, _def_font->getSize() );
    // When the book starts with a top margin (the collapsed top margins of the first DocFragment
    // and its first children), the full rendering has shifted down by that margin the parent of
    // all DocFragments (the top <body>, child of the root node). We render from the absolute y
    // base_y, so provide the absolute y of this parent: our DocFragment will have its right y
    // relative to it, and getAbsRect() will be accurate while rendering (renderTable() uses it
    // to position the lines it adds for page splitting).
    int parent_y = base_y - base_rel_y;
    // A DocFragment that is not the first follows some content in a full rendering: lay it
    // out as such, so its page-break-before is ensured as with the full rendering (without
    // the ALLOW_PAGE_BREAK_WHEN_NO_CONTENT rendering flag, it would be ignored as at the start
    // of the document, and its collapsed top margin discarded at the top of its first page).
    bool starts_after_content = node->getNodeIndex() > 0;
    renderBlockElement( context, node, 0, base_y, _page_width, _partial_rerendering_usable_left_overflow,
                        _partial_rerendering_usable_right_overflow, REND_DIRECTION_UNSET, NULL,
                        getRenderBlockRenderingFlags(), parent_y, starts_after_content );
    _renderedBlockCache.restoreSize(); // Restore original cache size
    savePartialFootNotes( context ); // (rendered at absolute y)
    addPartialFootNotes( context, node );
    context.Finalize(); // build the new pages
        // Footnotes located in other DocFragments are included: laid out by prepareLinkedFootNotes(),
        // their lines were added by addPartialFootNotes(), relative to their node.

    // Reset this DocFragment relative y to our expected value
    {
        RenderRectAccessor fmt( node );
        fmt.setY( base_rel_y );
        fmt.push();
    }
    // Compute the delta of height changed, which next fragments should be shifted by
    lvRect new_rc;
    node->getAbsRect(new_rc);
    int orig_h = orig_rc.bottom - base_y;
    // int new_h = new_rc.bottom - base_y;
    int next_fragments_shift_y = new_rc.bottom - orig_rc.bottom;
    // printf("fixing fragment %d (%d ~ %d => %d , +%d => +%d)\n", node->getNodeIndex(), base_y, orig_rc.top, new_rc.top, orig_h, new_h);

    // Update all next DocFragments' relative y
    ldomNode * parent = node->getParentNode();
    int nb_siblings = parent->getChildCount();
    for (int idx = node->getNodeIndex()+1; idx < nb_siblings; idx++) {
        ldomNode * sibling = parent->getChildNode(idx);
        RenderRectAccessor sfmt( sibling );
        // printf("fixing sibling %d (%d => %d +%d)\n", idx, sfmt.getY(), sfmt.getY() + next_fragments_shift_y, sfmt.getHeight());
        sfmt.setY(sfmt.getY() + next_fragments_shift_y);
        sfmt.push();
    }
    while ( parent ) {
        // Update parents' heights
        RenderRectAccessor pfmt( parent );
        pfmt.setHeight(pfmt.getHeight() + next_fragments_shift_y);
        pfmt.push();
        parent = parent->getParentNode();
    }

    // Replace the original pages this DocFragment previously rendered to,
    // with the one we just build.
    if ( _doc_pages ) {
        bool is_last_fragment = node->getNodeIndex() == nb_siblings - 1;
        _doc_pages->replacePages(base_y, orig_h, &newpages, next_fragments_shift_y, is_last_fragment);
    }

    _rendering_fragments.remove( node->getDataIndex() );
    if ( !footnotes_complete ) {
        // Some of our footnotes are in a DocFragment whose rendering had us rendered first:
        // have us rendered again when drawn, once they are saved.
        _rendered_fragments.remove( node->getDataIndex() );
    }
    _partial_rerenderings_count++;
    return true;
    // We don't do anything more: this should allow most of crengine features like
    // turning pages and jumping to xpointers to work, but some cached stuff like
    // the ToC may not be up to date. We'd rather not spend additional time
    // rebuilding them and get quicker drawing.
    // KOReader, which has even more caching on its frontend side, will stay in
    // a degraded state, and will ensure a full rerendering in the background and
    // a cache save, and will soon reload the document from that new cache.
}

bool ldomDocument::render( LVRendPageList * pages, LVDocViewCallback * callback, int width, int dy,
                           bool showCover, int y0, font_ref_t def_font, int def_interline_space,
                           CRPropRef props, int usable_left_overflow, int usable_right_overflow )
{
    CRLog::info("Render is called for width %d, pageHeight=%d, fontFace=%s, docFlags=%d", width, dy, def_font->getTypeFace().c_str(), getDocFlags() );
    CRLog::trace("initializing default style...");
    //persist();
//    {
//        lUInt32 styleHash = calcStyleHash();
//        styleHash = styleHash * 31 + calcGlobalSettingsHash();
//        CRLog::debug("Style hash before setRenderProps: %x", styleHash);
//    } //bool propsChanged =
    setRenderProps( width, dy, showCover, y0, def_font, def_interline_space, props );

    // update styles
//    if ( getRootNode()->getStyle().isNull() || getRootNode()->getFont().isNull()
//        || _docFlags != _hdr.render_docflags
//        || width!=_hdr.render_dx || dy!=_hdr.render_dy || defStyleHash!=_hdr.stylesheet_hash ) {
//        CRLog::trace("init format data...");
//        getRootNode()->recurseElements( initFormatData );
//    } else {
//        CRLog::trace("reusing existing format data...");
//    }

    if ( !_rendered ) {
        // We have loaded the document and applied styles: drop this cache
        _styleSheetCache.clear();
    }
    bool was_just_rendered_from_cache = _just_rendered_from_cache; // cleared by checkRenderContext()
    if ( !checkRenderContext() ) {
        // Remember these, in case we later do partial rerenderings
        _partial_rerendering_usable_left_overflow = usable_left_overflow;
        _partial_rerendering_usable_right_overflow = usable_right_overflow;

        // If partial rerendering enabled, we won't do more than this. The work will happen at drawing time.
        if ( _rendered && _partial_rerendering_enabled && !was_just_rendered_from_cache ) {
            // We need the document to be once fully renderered to be able to do partial rerenderings
            // of fragments. (Not if was_just_rendered_from_cache, as if checkRenderContext() detected
            // this cache is invalid, we want to have a full rerendering.)

            // Be careful with the existing cache
            if (_cacheFile) {
                // Flush any pending write, mostly caused by updateHeader(), which doesn't Flush(),
                // that may have been called on a newly created cache file: otherwise, we may have
                // what it has written and yet not flushed, written over (at document close time)
                // by any cache file we may have rebuild in the background, even if we don't write
                // anything anymore thanks to setCacheFileStale(false) we set next below.
                CRTimerUtil infinite;
                _cacheFile->flush(false, infinite);
            }
            // Be sure we don't save a cache with partial rendering stuff: any previous cache (even
            // the one we opened from) will be fine if we are going to reload from it: the DOM will
            // be available, and if the rendering hash doesn't match, a full rerendering will be made.
            setCacheFileStale(false);

            // We need to init the styles of the root node and the parent node of the DocFragments,
            // so each DocFragment we will partially render can inherit updated styles from it.
            getRootNode()->initNodeStyle();
            getRootNode()->getChildNode(0)->initNodeStyle();
            // Resets list items info (ie. padding, which may depend on the font size). This affects
            // the whole document, but they will be recomputed when needed.
            resetNodeNumberingProps();

            // Save rendering settings and hash, so a next checkRenderContext() can notice any new change
            updateRenderContext();
            // Forget the partial renderings and their footnotes: going back to earlier settings (ie. rotating
            // back) gives the same _doc_rendering_hash, but these footnotes may have been laid out since.
            _rendered_fragments.clear();
            _styled_fragments.clear();
            _partial_footnotes.clear();
            // Let frontend know some partial rerenderings is needed, so it can trigger drawing
            // of the current page and get the current DocFragment partially rerendered.
            _rerendering_delayed = true;
            // A partial rerendering will update LVDocView's m_pages in-place: keep it reachable.
            _doc_pages = pages;
            // Pretend to LVDocView::Render() that no rerendering was done, to avoid some of its work
            return false;
        }

        if ( _nodeDisplayStyleHashInitial == NODE_DISPLAY_STYLE_HASH_UNINITIALIZED ) { // happen when just loaded
            // For knowing/debugging cases when node styles set up during loading
            // is invalid (should happen now only when EPUB has embedded fonts
            // or some pseudoclass like :last-child has been met).
            printf("CRE: styles re-init needed after load, re-rendering\n");
        }
        CRLog::info("rendering context is changed - full render required...");
        // Clear LFormattedTextRef cache
        _renderedBlockCache.clear();
        CRLog::trace("init format data...");
        //CRLog::trace("validate 1...");
        //validateDocument();
        CRLog::trace("Dropping existing styles...");
        //CRLog::debug( "root style before drop style %d", getNodeStyleIndex(getRootNode()->getDataIndex()));
        dropStyles();
        //CRLog::debug( "root style after drop style %d", getNodeStyleIndex(getRootNode()->getDataIndex()));

        // After having dropped styles, which should have dropped most references
        // to fonts instances, we want to drop these fonts instances.
        // Mostly because some fallback fonts, possibly synthetized (fake bold and
        // italic) may have been instantiated in the late phase of text rendering.
        // We don't want such instances to be used for styles as it could cause some
        // cache check issues (perpetual "style hash mismatch", as these synthetised
        // fonts would not yet be there when loading from cache).
        gc();

        //ldomNode * root = getRootNode();
        //css_style_ref_t roots = root->getStyle();
        //CRLog::trace("validate 2...");
        //validateDocument();

        // initNodeRendMethod() (and setNodeStyle() with pseudo elements) may wish to box or
        // create elements, but may be prevented from doing so by an existing cache file
        _boxingWishedButPreventedByCache = false;

        // Reset counters (quotes nesting levels...)
        TextLangMan::resetCounters();

        CRLog::trace("Save stylesheet...");
        _stylesheet.push();
        CRLog::trace("Init node styles...");
        applyDocumentStyleSheet();
        getRootNode()->initNodeStyleRecursive( callback );
        _styleSheetCache.clear();
        CRLog::trace("Restoring stylesheet...");
        _stylesheet.pop();

        CRLog::trace("init render method...");
        getRootNode()->initNodeRendMethodRecursive();

//        getRootNode()->setFont( _def_font );
//        getRootNode()->setStyle( _def_style );
        updateRenderContext();

        // DEBUG dump of render methods
        //dumpRendMethods( getRootNode(), cs32(" - ") );
//        lUInt32 styleHash = calcStyleHash();
//        styleHash = styleHash * 31 + calcGlobalSettingsHash();
//        CRLog::debug("Style hash: %x", styleHash);

        _rendered = false;
    }
    if ( !_rendered ) {
        if ( callback ) {
            callback->OnFormatStart();
        }
        _renderedBlockCache.reduceSize(1); // Reduce size to save some checking and trashing time
        setCacheFileStale(true); // new rendering: cache file will be updated
        _toc_from_cache_valid = false;
        // force recalculation of page numbers (even if not computed in this
        // session, they will be when loaded from cache next session)
        m_toc.invalidatePageNumbers();
        m_pagemap.invalidatePageInfo();
        pages->clear();
        if ( showCover )
            pages->add( new LVRendPageInfo( _page_height ) );
        LVRendPageContext context( pages, _page_height, _def_font->getSize() );
        int numFinalBlocks = calcFinalBlocks();
        CRLog::info("Final block count: %d", numFinalBlocks);
        context.setCallback(callback, numFinalBlocks);
        //updateStyles();
        CRLog::trace("rendering...");
        renderBlockElement( context, getRootNode(), 0, y0, width, usable_left_overflow, usable_right_overflow );
        _rendered = true;
    #if 0 //def _DEBUG
        LVStreamRef ostream = LVOpenFileStream( "test_save_after_init_rend_method.xml", LVOM_WRITE );
        saveToStream( ostream, "utf-16" );
    #endif
        gc();
        CRLog::trace("finalizing... fonts.length=%d", _fonts.length());
        context.Finalize();
        updateRenderContext();
        _pagesData.reset();
        pages->serialize( _pagesData );
        _renderedBlockCache.restoreSize(); // Restore original cache size

        if ( _nodeDisplayStyleHashInitial == NODE_DISPLAY_STYLE_HASH_UNINITIALIZED ) {
            // If _nodeDisplayStyleHashInitial has not been initialized from its
            // former value from the cache file, we use the one computed (just
            // above in updateRenderContext()) after the first full rendering
            // (which has applied styles and created the needed autoBoxing nodes
            // in the DOM). It is coherent with the DOM built up to now.
            _nodeDisplayStyleHashInitial = _nodeDisplayStyleHash;
            CRLog::info("Initializing _nodeDisplayStyleHashInitial after first rendering: %x", _nodeDisplayStyleHashInitial);
            // We also save it directly into DocFileHeader _hdr (normally,
            // updateRenderContext() does this, but doing it here avoids
            // a call and an expensive CalcStyleHash)
            _hdr.node_displaystyle_hash = _nodeDisplayStyleHashInitial;
        }

        if ( callback ) {
            callback->OnFormatEnd();
            callback->OnDocumentReady();
        }

        //saveChanges();

        //persist();
        dumpStatistics();

        return true; // full (re-)rendering done

    } else {
        CRLog::info("rendering context is not changed - no render!");
        if ( was_just_rendered_from_cache && _pagesData.pos() ) {
            _pagesData.setPos(0);
            pages->deserialize( _pagesData );
        }
        CRLog::info("%d rendered pages found", pages->length() );

        if ( was_just_rendered_from_cache && callback )
            callback->OnDocumentReady();

        return false; // no (re-)rendering needed
    }

}
#endif

void lxmlDocBase::setNodeTypes( const elem_def_t * node_scheme )
{
    if ( !node_scheme )
        return;
    for ( ; node_scheme && node_scheme->id != 0; ++node_scheme )
    {
        _elementNameTable.AddItem(
            node_scheme->id,               // ID
            lString32(node_scheme->name),  // Name
            &node_scheme->props );  // ptr
    }
}

// set attribute types from table
void lxmlDocBase::setAttributeTypes( const attr_def_t * attr_scheme )
{
    if ( !attr_scheme )
        return;
    for ( ; attr_scheme && attr_scheme->id != 0; ++attr_scheme )
    {
        _attrNameTable.AddItem(
            attr_scheme->id,               // ID
            lString32(attr_scheme->name),  // Name
            NULL);
    }
    _idAttrId = _attrNameTable.idByName("id");
}

// set namespace types from table
void lxmlDocBase::setNameSpaceTypes( const ns_def_t * ns_scheme )
{
    if ( !ns_scheme )
        return;
    for ( ; ns_scheme && ns_scheme->id != 0; ++ns_scheme )
    {
        _nsNameTable.AddItem(
            ns_scheme->id,                 // ID
            lString32(ns_scheme->name),    // Name
            NULL);
    }
}

// set node/attribute/namespace types by copying them from an other document
void lxmlDocBase::setAllTypesFrom( lxmlDocBase * d )
{
    // Simpler to just serialize and deserialize them all
    SerialBuf buf(0, true);
    d->_elementNameTable.serialize( buf );
    buf << d->_nextUnknownElementId;
    d->_attrNameTable.serialize( buf );
    buf << d->_nextUnknownAttrId;
    d->_nsNameTable.serialize( buf );
    buf << d->_nextUnknownNsId;

    buf.setPos(0);
    _elementNameTable.deserialize( buf );
    buf >> _nextUnknownElementId;
    _attrNameTable.deserialize( buf );
    buf >> _nextUnknownAttrId;
    _nsNameTable.deserialize( buf );
    buf >> _nextUnknownNsId;
}

void lxmlDocBase::dumpUnknownEntities( const char * fname )
{
    FILE * f = fopen( fname, "wt" STDIO_CLOEXEC );
    if ( !f )
        return;
    fprintf(f, "Unknown elements:\n");
    _elementNameTable.dumpUnknownItems(f, UNKNOWN_ELEMENT_TYPE_ID);
    fprintf(f, "-------------------------------\n");
    fprintf(f, "Unknown attributes:\n");
    _attrNameTable.dumpUnknownItems(f, UNKNOWN_ATTRIBUTE_TYPE_ID);
    fprintf(f, "-------------------------------\n");
    fprintf(f, "Unknown namespaces:\n");
    _nsNameTable.dumpUnknownItems(f, UNKNOWN_NAMESPACE_TYPE_ID);
    fprintf(f, "-------------------------------\n");
    fclose(f);
}

lString32Collection lxmlDocBase::getUnknownEntities()
{
    lString32Collection unknown_entities;
    unknown_entities.add( _elementNameTable.getUnknownItems(UNKNOWN_ELEMENT_TYPE_ID) );
    unknown_entities.add( _attrNameTable.getUnknownItems(UNKNOWN_ATTRIBUTE_TYPE_ID) );
    unknown_entities.add( _nsNameTable.getUnknownItems(UNKNOWN_NAMESPACE_TYPE_ID) );
    return unknown_entities;
}


#if BUILD_LITE!=1
static const char * id_map_list_magic = "MAPS";
static const char * elem_id_map_magic = "ELEM";
static const char * attr_id_map_magic = "ATTR";
static const char * attr_value_map_magic = "ATTV";
static const char * ns_id_map_magic =   "NMSP";
static const char * node_by_id_map_magic = "NIDM";

typedef struct {
    lUInt32 key;
    lUInt32 value;
} id_node_map_item;

int compare_id_node_map_items(const void * item1, const void * item2) {
    id_node_map_item * v1 = (id_node_map_item*)item1;
    id_node_map_item * v2 = (id_node_map_item*)item2;
    if (v1->key > v2->key)
        return 1;
    if (v1->key < v2->key)
        return -1;
    return 0;
}

/// serialize to byte array (pointer will be incremented by number of bytes written)
void lxmlDocBase::serializeMaps( SerialBuf & buf )
{
    if ( buf.error() )
        return;
    int pos = buf.pos();
    buf.putMagic( id_map_list_magic );
    buf.putMagic( elem_id_map_magic );
    _elementNameTable.serialize( buf );
    buf << _nextUnknownElementId; // Next Id for unknown element
    buf.putMagic( attr_id_map_magic );
    _attrNameTable.serialize( buf );
    buf << _nextUnknownAttrId;    // Next Id for unknown attribute
    buf.putMagic( ns_id_map_magic );
    _nsNameTable.serialize( buf );
    buf << _nextUnknownNsId;      // Next Id for unknown namespace
    buf.putMagic( attr_value_map_magic );
    _attrValueTable.serialize( buf );

    int start = buf.pos();
    buf.putMagic( node_by_id_map_magic );
    lUInt32 cnt = _idNodeMap.length();
    buf << cnt;
    if (cnt > 0)
    {
        // sort items before serializing!
        id_node_map_item * array = new id_node_map_item[cnt];
        int i = 0;
        LVHashTable<lUInt32,lInt32>::iterator ii = _idNodeMap.forwardIterator();
        for ( LVHashTable<lUInt32,lInt32>::pair * p = ii.next(); p!=NULL; p = ii.next() ) {
            array[i].key = (lUInt32)p->key;
            array[i].value = (lUInt32)p->value;
            i++;
        }
        qsort(array, cnt, sizeof(id_node_map_item), &compare_id_node_map_items);
        for (i = 0; i < (int)cnt; i++)
            buf << array[i].key << array[i].value;
        delete[] array;
    }
    buf.putMagic( node_by_id_map_magic );
    buf.putCRC( buf.pos() - start );

    buf.putCRC( buf.pos() - pos );
}

/// deserialize from byte array (pointer will be incremented by number of bytes read)
bool lxmlDocBase::deserializeMaps( SerialBuf & buf )
{
    if ( buf.error() )
        return false;
    int pos = buf.pos();
    buf.checkMagic( id_map_list_magic );
    buf.checkMagic( elem_id_map_magic );
    _elementNameTable.deserialize( buf );
    buf >> _nextUnknownElementId; // Next Id for unknown element

    if ( buf.error() ) {
        CRLog::error("Error while deserialization of Element ID map");
        return false;
    }

    buf.checkMagic( attr_id_map_magic );
    _attrNameTable.deserialize( buf );
    buf >> _nextUnknownAttrId;    // Next Id for unknown attribute

    if ( buf.error() ) {
        CRLog::error("Error while deserialization of Attr ID map");
        return false;
    }


    buf.checkMagic( ns_id_map_magic );
    _nsNameTable.deserialize( buf );
    buf >> _nextUnknownNsId;      // Next Id for unknown namespace

    if ( buf.error() ) {
        CRLog::error("Error while deserialization of NS ID map");
        return false;
    }

    buf.checkMagic( attr_value_map_magic );
    _attrValueTable.deserialize( buf );

    if ( buf.error() ) {
        CRLog::error("Error while deserialization of AttrValue map");
        return false;
    }

    int start = buf.pos();
    buf.checkMagic( node_by_id_map_magic );
    lUInt32 idmsize;
    buf >> idmsize;
    _idNodeMap.clear();
    if ( idmsize < 20000 )
        _idNodeMap.resize( idmsize*2 );
    for ( unsigned i=0; i<idmsize; i++ ) {
        lUInt32 key;
        lUInt32 value;
        buf >> key;
        buf >> value;
        _idNodeMap.set( key, value );
        if ( buf.error() )
            return false;
    }
    buf.checkMagic( node_by_id_map_magic );

    if ( buf.error() ) {
        CRLog::error("Error while deserialization of ID->Node map");
        return false;
    }

    buf.checkCRC( buf.pos() - start );

    if ( buf.error() ) {
        CRLog::error("Error while deserialization of ID->Node map - CRC check failed");
        return false;
    }

    buf.checkCRC( buf.pos() - pos );

    return !buf.error();
}
#endif

static bool IsEmptySpace( const lChar32 * text, int len )
{
   for (int i=0; i<len; i++)
      if ( text[i]!=' ' && text[i]!='\r' && text[i]!='\n' && text[i]!='\t')
         return false;
   return true;
}

static bool IsDrawableImageType( const lString32 & type ) // lowercased MIME type
{
    return type.startsWith(U"image/") && type != U"image/bmp" && type != U"image/x-bmp"
                && type != U"image/x-ms-bmp" && type != U"image/tiff";
}

bool ldomNode::isWhitespaceText() const
{
    if ( !isText() )
        return false;
    const lString8 s8(getText8());
    const lChar8 * text = s8.c_str();
    int len = s8.length();
    for ( int i=0; i<len; i++ )
        if ( text[i]!=' ' && text[i]!='\r' && text[i]!='\n' && text[i]!='\t' )
            return false;
    return true;
}


/////////////////////////////////////////////////////////////////
/// lxmlElementWriter

static bool IS_FIRST_BODY = false;

ldomElementWriter::ldomElementWriter(ldomDocument * document, lUInt16 nsid, lUInt16 id, ldomElementWriter * parent, bool insert_before_last_child)
    : _parent(parent), _document(document), _tocItem(NULL), _isBlock(true), _isSection(false),
      _stylesheetIsSet(false), _bodyEnterCalled(false), _pseudoElementAfterChildIndex(-1)
{
    //logfile << "{c";
    _typeDef = _document->getElementTypePtr( id );
    _flags = 0;
    if ( (_typeDef && _typeDef->white_space >= css_ws_pre_line) || (_parent && _parent->getFlags()&TXTFLG_PRE) )
        _flags |= TXTFLG_PRE; // Parse as PRE: pre-line, pre, pre-wrap and break-spaces
    if ( _typeDef )
        _isBlock = _typeDef->display > css_d_inline && _typeDef->display != css_d_none;
        // These will be updated in ldomElementWriter::onBodyEnter() after we have
        // set styles to this node, so we'll get the real white_space and display
        // values to use for parsing any children text node.

    _isSection = (id==el_section);

    #if MATHML_SUPPORT==1
        _insideMathML = (_parent && _parent->_insideMathML) || (id==el_math && _document->isDefStyleSet());
            // (Don't handle any MathML stuff when no default style set, ie. when called from getBalancedHTML())
    #endif

    // Default (for elements not specified in fb2def.h) is to allow text
    // (except for the root node which must have children)
    _allowText = _typeDef ? _typeDef->allow_text : (_parent?true:false);

    // For historical reasons, in the HTML syntax, a leading newline character
    // immediately following the pre element start tag is stripped.
    //   https://html.spec.whatwg.org/multipage/grouping-content.html#the-pre-element
    //   https://html.spec.whatwg.org/multipage/syntax.html#element-restrictions
    _stripLeadingNewlineChar = id==el_pre || id==el_textarea;

    // We can have SVG embedded in HTML. We can't just parse it as text until meeting </svg>
    // as <svg> can be nested: we need to properly parse them here to be sure we don't mess
    // their content. We'll then be able to serialize it back with writeSVGNode().
    // There are a few pecularities though, that we need to handle.
    _insideSVG = (_parent && _parent->_insideSVG) || (id==el_svg);
    if ( _insideSVG ) {
        // Some SVG tags are camelCase, and LunaSVG expect them as that. We want
        // to get them pristine when serializing back with writeSVGNode().
        _flags |= TXTFLG_CASE_SENSITIVE_TAGS_ATTRS;
        // SVG's only meaningful text is inside these elements (title, desc and metadata
        // won't be displayed, but keeping them may allow searching in them)
        _allowText = id == el_style || id == el_text || id == el_tspan || id == el_textPath ||
                     id == el_title || id == el_desc || id == el_metadata;
        // Moreover, we will parse their content as PRE to not strip anything and
        // to be able to serialize the source text as is: LunaSVG text support
        // will then do some trimming if needed. We will also re-ensure that
        // in onBodyEnter().
        if ( _insideSVG && _allowText ) {
            _flags |= TXTFLG_PRE;
        }
    }

    // Re-introduce bugs for older DOM versions
    if (_document->getDOMVersionRequested() < 20210904) { // revert what was changed 20210904
        _stripLeadingNewlineChar = false; // wasn't handled
        if (_document->getDOMVersionRequested() < 20180528) { // revert what was changed 20180528
            // <hr>, <ul>, <ol>, <dl>, <output>, <section>, <svg> didn't allow text
            if ( id==el_hr || id==el_ul || id==el_ol || id==el_dl ||
                    id==el_output || id==el_section || id==el_svg ) {
                _allowText = false;
            }
            // <code> was white-space: pre
            if ( id==el_code ) {
                _flags |= TXTFLG_PRE;
            }
        }
    }

    if (_parent) {
        lUInt32 index = _parent->getElement()->getChildCount();
        if ( insert_before_last_child )
            index--;
        _element = _parent->getElement()->insertChildElement( index, nsid, id );
        if ( parent->_stripLeadingNewlineChar ) {
            // We have inserted a node child in a <PRE>, we don't need to care about further text children
            parent->_stripLeadingNewlineChar = false;
        }
    }
    else
        _element = _document->getRootNode(); //->insertChildElement( (lUInt32)-1, nsid, id );
    if ( id==el_body ) {
        if ( IS_FIRST_BODY ) {
            _tocItem = _document->getToc();
            //_tocItem->clear();
            IS_FIRST_BODY = false;
        }
        else {
            int fmt = _document->getProps()->getIntDef(DOC_PROP_FILE_FORMAT_ID, doc_format_none);
            if ( fmt == doc_format_fb2 || fmt == doc_format_fb3 ) {
                // Add FB2 2nd++ BODYs' titles (footnotes and endnotes) in the TOC
                // (but not their own children that are <section>)
                _isSection = true; // this is just to have updateTocItem() called
                // Also add the "NonLinear" attribute so these other BODYs are flagged
                // as non-linear and can be hidden by frontend code that handles this
                // (this is actually suggested by the FB2 specs: "... multiple
                // bodies are used for additional information, like footnotes,
                // that do not appear in the main book flow. The first body is
                // presented to the reader by default, and content in the other
                // bodies should be accessible by hyperlinks.")
                addAttribute( 0, attr_NonLinear, U"" );
            }
        }
    }
    //logfile << "}";
}

lUInt32 ldomElementWriter::getFlags()
{
    return _flags;
}

static bool isBlockNode( ldomNode * node )
{
    if ( !node->isElement() )
        return false;
#if BUILD_LITE!=1
    if ( node->getStyle()->display <= css_d_inline || node->getStyle()->display == css_d_none ) {
        return false;
    }
    return true;
#else
    return true;
#endif
}

static bool isInlineNode( ldomNode * node )
{
    if ( node->isText() )
        return true;
    //int d = node->getStyle()->display;
    //return ( d==css_d_inline || d==css_d_run_in );
    int m = node->getRendMethod();
    return m == erm_inline;
}

static bool isFloatingNode( ldomNode * node )
{
    if ( node->isText() )
        return false;
    return node->getStyle()->float_ > css_f_none;
}

static bool isNotBoxWrappingNode( ldomNode * node )
{
    if ( BLOCK_RENDERING_N(node, PREPARE_FLOATBOXES) && node->getStyle()->float_ > css_f_none )
        return false; // floatBox
    // isBoxingInlineBox() already checks for BLOCK_RENDERING_BOX_INLINE_BLOCKS)
    return !node->isBoxingInlineBox();
}

static bool isNotBoxingInlineBoxNode( ldomNode * node )
{
    return !node->isBoxingInlineBox();
}

static lString32 getSectionHeader( ldomNode * section )
{
    lString32 header;
    if ( !section || section->getChildCount() == 0 )
        return header;
    ldomNode * child = section->getChildElementNode(0, el_title);
    if ( !child )
        return header;
    header = child->getText(U' ', 1024);
    return header;
}

lString32 ldomElementWriter::getPath()
{
    if ( !_path.empty() || _element->isRoot() )
        return _path;
    _path = _parent->getPath() + "/" + _element->getXPathSegment();
    return _path;
}

void ldomElementWriter::updateTocItem()
{
    if ( !_isSection )
        return;
    if ( !_parent )
        return;
    if ( _parent->_tocItem ) { // <section> in the first <body>
        lString32 title = getSectionHeader( _element );
        //CRLog::trace("TOC ITEM: %s", LCSTR(title));
        _tocItem = _parent->_tocItem->addChild(title, ldomXPointer(_element,0), getPath() );
    }
    else if ( getElement()->getNodeId() == el_body ) { // 2nd, 3rd... <body>, in FB2 documents
        lString32 title = getSectionHeader( _element );
        _document->getToc()->addChild(title, ldomXPointer(_element,0), getPath() );
    }
    _isSection = false;
}

void ldomElementWriter::onBodyEnter()
{
    _bodyEnterCalled = true;
#if BUILD_LITE!=1
    //CRLog::trace("onBodyEnter() for node %04x %s", _element->getDataIndex(), LCSTR(_element->getNodeName()));
    if ( _document->isDefStyleSet() && _element ) {
        _element->initNodeStyle();
//        if ( _element->getStyle().isNull() ) {
//            CRLog::error("error while style initialization of element %x %s", _element->getNodeIndex(), LCSTR(_element->getNodeName()) );
//            crFatalError();
//        }
        int nb_children = _element->getChildCount();
        if ( nb_children > 0 ) {
            // The only possibility for this element being built to have children
            // is if the above initNodeStyle() has applied to this node some
            // matching selectors that had ::before or ::after, which have then
            // created one or more pseudoElem children. But let's be sure of that.
            for ( int i=0; i<nb_children; i++ ) {
                ldomNode * child = _element->getChildNode(i);
                if ( child->getNodeId() == el_pseudoElem ) {
                    if ( child->hasAttribute(attr_Before) ) {
                        // The "Before" pseudo element (not part of the XML)
                        // needs to have its style applied. As it has no
                        // children, we can also init its rend method.
                        child->initNodeStyle();
                        child->initNodeRendMethod();
                    }
                    else if ( child->hasAttribute(attr_After) ) {
                        // For the "After" pseudo element, we need to wait
                        // for all real children to be added, to move it
                        // as its right position (last), to init its style
                        // (because of "content:close-quote", whose nested
                        // level need to have seen all previous nodes to
                        // be accurate) and its rendering method.
                        // We'll do that in onBodyExit() when called for
                        // this node.
                        _pseudoElementAfterChildIndex = i;
                    }
                }
            }
        }
        _isBlock = isBlockNode(_element);
        // If initNodeStyle() has set "white-space: pre" or alike, update _flags
        if ( _element->getStyle()->white_space >= css_ws_pre_line) {
            _flags |= TXTFLG_PRE;
        }
        else {
            _flags &= ~TXTFLG_PRE;
        }
        if ( _insideSVG && _allowText ) { // Re-force PRE if inside SVG
            _flags |= TXTFLG_PRE;
        }
    } else {
    }
    if ( _isSection ) {
        if ( _parent && _parent->_isSection ) {
            _parent->updateTocItem();
        }

    }
#endif
}

void ldomNode::ensurePseudoElement( bool is_before ) {
#if BUILD_LITE!=1
    if ( getNodeId() == el_DocFragment || getNodeId() == el_html ) {
        // These elements are top most and may get re-initNodeStyle() from
        // their <body> sub-element: adding children may cause issues
        // (and using pseudo elements on them feels hackish): ignore them.
        return;
    }
    // This node should get that pseudoElement, but it might already be there,
    // so check if there is already one, and if not, create it.
    // This happens usually in the initial loading phase, but it might in a
    // re-rendering if the pseudo element is introduced by a change in styles.
    int insertChildIndex = -1;
    int nb_children = getChildCount();
    if ( is_before ) { // ::before
        // ::before should be at position 0, or at position 1 if FirstLine is at position 0.
        insertChildIndex = 0; // default: insert first
        if ( nb_children > 0 ) {
            ldomNode * child = getChildNode(0);
            // pseudoElem might have been wrapped by a inlineBox, autoBoxing, floatBox...
            while ( child && child->isBoxingNode() && child->getChildCount()>0 )
                child = child->getChildNode(0);
            if ( child && child->getNodeId() == el_pseudoElem && child->hasAttribute(attr_Before) ) {
                // Already there at position 0, no need to create it
                insertChildIndex = -1;
            }
            else if ( child && child->getNodeId() == el_pseudoElem && child->hasAttribute(attr_FirstLine) ) {
                // FirstLine is at position 0; ::before belongs at position 1
                insertChildIndex = 1;
                if ( nb_children > 1 ) {
                    ldomNode * child1 = getChildNode(1);
                    while ( child1 && child1->isBoxingNode() && child1->getChildCount()>0 )
                        child1 = child1->getChildNode(0);
                    if ( child1 && child1->getNodeId() == el_pseudoElem && child1->hasAttribute(attr_Before) ) {
                        // Already there at position 1, no need to create it
                        insertChildIndex = -1;
                    }
                }
            }
        }
    }
    else { // ::after
        // In the XML loading phase, this one might be either first,
        // or second if there's already a Before. In the re-rendering
        // phase, it would have been moved as the last node. In all these
        // cases, it is always the last at the moment we are checking.
        insertChildIndex = nb_children; // always to be inserted last, if not already there
        if ( nb_children > 0 ) {
            ldomNode * child = getChildNode(nb_children-1); // should always be found as the last node
            // pseudoElem might have been wrapped by a inlineBox, autoBoxing, floatBox...
            while ( child && child->isBoxingNode() && child->getChildCount()>0 )
                child = child->getChildNode(child->getChildCount()-1);
            if ( child && child->getNodeId() == el_pseudoElem && child->hasAttribute(attr_After) ) {
                // Already there, no need to create it
                insertChildIndex = -1;
            }
        }
    }
    if ( insertChildIndex >= 0 ) {
        if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
            getDocument()->setBoxingWishedButPreventedByCache();
        }
        else {
            ldomNode * pseudo = insertChildElement( insertChildIndex, LXML_NS_NONE, el_pseudoElem );
            lUInt16 attribute_id = is_before ? attr_Before : attr_After;
            pseudo->setAttributeValue(LXML_NS_NONE, attribute_id, U"");
            // We are called by lvrend.cpp setNodeStyle(), after the parent
            // style and font have been fully set up. We could set this pseudo
            // element style with pseudo->initNodeStyle(), as it can inherit
            // properly, but we should not:
            // - when re-rendering, initNodeStyleRecursive()/updateStyleDataRecursive()
            //   will iterate thru this node we just added as a child, and do it.
            // - when XML loading, we could do it for the "Before" pseudo element,
            //   but for the "After" one, we need to wait for all real children to be
            //   added and have their style applied - just because they can change
            //   open-quote/close-quote nesting levels - to be sure we get the
            //   proper nesting level quote char for the After node.
            // So, for the XML loading phase, we do that in onBodyEnter() and
            // onBodyExit() when called on the parent node.
        }
    }

#endif
}

void ldomNode::ensureFirstLetter(bool initStyle) {
#if BUILD_LITE!=1
    // This method handles ::first-letter pseudo element creation in 3 contexts:
    // 1. Initial DOM building (setNodeStyle context): sets attr_HasFirstLetter,
    //    but doesn't create pseudoElem yet; there are no children, we would not
    //    find any text node that could provide a first letter.
    // 2. Initial DOM building (onBodyExit context): now that children have been
    //    added to the DOM, finds first text node having text, and creates
    //    the pseudoElem[FirstLetter]
    // 3. Stylesheet re-application (setNodeStyle context after re-rendering):
    //    if element has children and needs ::first-letter, finds first text node
    //    and creates pseudoElem
    // initStyle parameter:
    //   - true: call initNodeStyle() on newly created pseudoElem (during DOM building from onBodyExit)
    //   - false: skip initNodeStyle() as it will be called during recursive style pass (during stylesheet re-application)

    // Do nothing on a cloneNode, this will have been done on its source
    if ( getNodeId() == el_cloneNode ) {
        return;
    }

    // First, ensure the HasFirstLetter attribute is set
    if ( !hasAttribute(attr_HasFirstLetter) ) {
        setAttributeValue(LXML_NS_NONE, attr_HasFirstLetter, U"");
    }

    // If there are no children yet, we're in context 1 (setNodeStyle during initial DOM building)
    // (we made sure any ::before pseudoElem is added *after* this is called).
    // We'll be called again from onBodyExit, so just return
    if ( getChildCount() == 0 ) {
        return;
    }

    // Now, find the first visible non-empty text node and create the actual ::first-letter element
    // Use our usual non-recursive depth-first node walker code to walk
    // this element's children (excluding pseudo elements)
    ldomNode * firstTextNode = NULL;
    int firstLetterEndIndex = 0;
    ldomNode * topNode = this;
    ldomNode * n = topNode;
    if ( n && n->getChildCount() > 0 ) {
        int index = 0;
        n = n->getChildNode(index);
        while ( true ) {
            // Check the node only the first time we meet it (index == 0)
            if ( index == 0 ) {
                if ( n->isText() ) {
                    lString32 text = n->getText();
                    if ( text.length() > 0 ) {
                        // Found a non-empty text node, now find where the first letter ends, if any
                        int len = text.length();
                        int i = 0;
                        // Specs: https://drafts.csswg.org/css-pseudo/#first-letter-pattern
                        // (we do as we can with what we have easily)
                        // Skip leading non-letter characters (spaces, punctuation, etc.)
                        // until we find the first actual letter
                        bool foundFirstLetter = false;
                        int foundNonLetterIndex = -1;
                        while ( i < len ) {
                            lUInt16 props = lGetCharProps(text[i]);
                            if ( props & (CH_PROP_UPPER | CH_PROP_LOWER | CH_PROP_DIGIT | CH_PROP_SIGN) ) {
                                // Found the start of the first letter
                                foundFirstLetter = true;
                                break;
                            }
                            else if ( !(props & CH_PROP_SPACE) ) {
                                // Found another kind of char that is visible
                                // if we happen to not get foundFirstLetter in this text node,
                                // we will have to use it as first letter, even if some letters
                                // are found in a sibling element (ie. <p>(<em>Letter</em>) as
                                // we can't wrap across text nodes.
                                // This is as Firefox and Edge do.
                                foundNonLetterIndex = i;
                                // We could either add or not "&& foundNonLetterIndex < 0" to the check
                                // above to start grabbing below from the first non-space or the last one,
                                // which would give different results.
                                // Not adding it does as Firefox.
                                // Adding it would do more as Edge (except that Edge would stop
                                // depending on other conditions).
                                // Let's do simple, as Firefox.
                            }
                            i++;
                        }
                        if ( !foundFirstLetter && foundNonLetterIndex >= 0 ) {
                            // This first non-letter non-space should act as our first letter.
                            foundFirstLetter = true;
                            i = foundNonLetterIndex;
                        }
                        // Now grab any trailing modifiers/punctuation that are part of the first letter
                        if ( foundFirstLetter ) {
                            i++;
                            while ( i < len ) {
                                lUInt16 props = lGetCharProps(text[i]);
                                // Our CH_PROP_PUNCT being both the 2 PUNCT_OPEN and _CLOSE bits set,
                                // we have to go with this to exclude opening punct, by specs.
                                // Firefox properly exclude a '(', but Chrome/Edge do not.
                                // We can't easily exclude dashes, as the specs requires.
                                if ( (props & (CH_PROP_MODIFIER | CH_PROP_PUNCT)) &&
                                        ((props&CH_PROP_PUNCT) != CH_PROP_PUNCT_OPEN)) {
                                    i++;
                                }
                                else {
                                    break;
                                }
                            }
                            firstTextNode = n;
                            firstLetterEndIndex = i;
                            break;
                        }
                    }
                }
                else if ( n->getNodeId() == el_pseudoElem ) {
                    // Skip pseudo elements: jump to next sibling
                    index = n->getNodeIndex() + 1;
                    n = n->getParentNode();
                    if ( n == topNode && index >= n->getChildCount() )
                        break;
                    continue;
                }
                else if ( !n->getStyle().isNull() && n->getStyle()->display == css_d_none ) {
                    // Skip display:none elements
                    index = n->getNodeIndex() + 1;
                    n = n->getParentNode();
                    if ( n == topNode && index >= n->getChildCount() )
                        break;
                    continue;
                }
                else if ( n->getNodeId() == el_br ) {
                    // A <br> before any text makes no first-letter
                    break;
                }
            }
            // Process next child
            if ( index < n->getChildCount() ) {
                n = n->getChildNode(index);
                index = 0;
                continue;
            }
            // No more child, get back to parent and have it process our sibling
            index = n->getNodeIndex() + 1;
            n = n->getParentNode();
            if ( n == topNode && index >= n->getChildCount() )
                break; // back to top node and all its children visited
        }
    }

    // If we found a first letter, create the ::first-letter pseudo
    // element if it is not already there
    if ( firstTextNode && firstLetterEndIndex > 0 ) {
        // We will always find or create the pseudoElem FirstLetter as
        // an immediate preceeding sibling of this firstTextNode
        // Note: textNodeIndex can be any value >= 0, not just 0, 1, or 2
        // (e.g., with <p><b> </b><em> </em>text, text node would be at index 2 or more)
        ldomNode * textNodeParent = firstTextNode->getParentNode();
        int textNodeIndex = firstTextNode->getNodeIndex();
        bool alreadyExists = false;
        if ( textNodeIndex >= 1 ) { // (if 0, we are sure to not find it)
            ldomNode * prevSibling = textNodeParent->getChildNode(textNodeIndex - 1);
            if ( prevSibling && prevSibling->isElement() ) {
                if ( prevSibling->getNodeId() == el_pseudoElem && prevSibling->hasAttribute(attr_FirstLetter) ) {
                    alreadyExists = true;
                }
                else if ( prevSibling->isBoxingNode() ) {
                    ldomNode * unboxed = prevSibling->getUnboxedFirstChild(true, el_pseudoElem);
                    if ( unboxed && unboxed->getNodeId() == el_pseudoElem && unboxed->hasAttribute(attr_FirstLetter) ) {
                        alreadyExists = true;
                    }
                }
            }
        }
        if ( !alreadyExists ) {
            // Insert FirstLetter at the text node's position (text node will shift forward)
            int insertPosition = textNodeIndex;
            ldomNode * firstLetterElem = textNodeParent->insertChildElement( insertPosition, LXML_NS_NONE, el_pseudoElem );
            // Store the first letter end index (= its length) in the attribute value as a string
            lString32 indexStr;
            indexStr << fmt::decimal(firstLetterEndIndex);
            firstLetterElem->setAttributeValue(LXML_NS_NONE, attr_FirstLetter, indexStr.c_str());
            // Init style and rend method only if requested (during DOM building by onBodyExit)
            // (after a re-rendering and stylesheet re-application, initNodeStyleRecursive()
            // will meet this new element again and will do that itself)
            if ( initStyle ) {
                firstLetterElem->initNodeStyle();
                firstLetterElem->initNodeRendMethod();
            }
        }
    }
#endif
}

// Find FirstLetter pseudoElem from a text node, returns NULL if not found or display:none
// (if textOffset is provided, sets it to the FirstLetter character count)
ldomNode * ldomNode::getFirstLetterPseudoElem(int * textOffset) const
{
    if ( !isText() ) // should be called on a text node
        return NULL;
    int nodeIndex = getNodeIndex();
    if ( nodeIndex == 0 ) // no previous sibling, so no pseudo-element before it
        return NULL;
    ldomNode * parent = getParentNode();
    if ( !parent )
        return NULL;

    // We made sure the FirstLetter pseudoElemn is just before its text node.
    // It may be as-is, or wrapped by a boxin element (most often a floatBBox)
    ldomNode * prevSibling = parent->getChildNode(nodeIndex - 1);
    if ( !prevSibling || !prevSibling->isElement() )
        return NULL;
    ldomNode * pseudoElem = NULL;
    if ( prevSibling->getNodeId() == el_pseudoElem && prevSibling->hasAttribute(attr_FirstLetter) ) {
        pseudoElem = prevSibling;
    }
    else if ( prevSibling->isBoxingNode() ) {
        ldomNode * unboxed = prevSibling->getUnboxedFirstChild(true, el_pseudoElem);
        if ( unboxed && unboxed->getNodeId() == el_pseudoElem && unboxed->hasAttribute(attr_FirstLetter) ) {
            pseudoElem = unboxed;
        }
    }
    if ( !pseudoElem )
        return NULL;
    // If existing but display:none, it should have no effect
    if ( pseudoElem->getStyle()->display == css_d_none ) {
        return NULL;
    }

    // If caller wants the textOffset, extract it from the attribute
    if ( textOffset ) {
        *textOffset = pseudoElem->getAttributeValue(attr_FirstLetter).atoi();
    }
    return pseudoElem;
}

// Find the text node following a FirstLetter pseudoElem, returns NULL if not found
ldomNode * ldomNode::getFirstLetterTextNode() const
{
    // This method should be called on a FirstLetter pseudoElem
    if ( !isElement() || getNodeId() != el_pseudoElem || !hasAttribute(attr_FirstLetter) )
        return NULL;
    // Find the next sibling text node
    ldomNode * nextSibling = getUnboxedNextSibling(false); // false = don't skip text nodes
    if ( nextSibling && nextSibling->isText() ) {
        return nextSibling;
    }
    return NULL;
}

// Helper function for ::first-line, to recursively clone a node and its children.
// Clones only store a reference (SrcId) to the original node.
// Queries (element name, attributes, text content...) can be delegated to the original
// node by using the ldomNode::*Effective*() variants of the existing methods.
static ldomNode * cloneNodeRecursively(ldomNode * source, ldomNode * parent) {
#if BUILD_LITE!=1
    if ( !source || !parent )
        return NULL;

    // Create a cloneNode element for both text and element nodes
    ldomNode * clone = parent->insertChildElement( parent->getChildCount(), LXML_NS_NONE, el_cloneNode );
    // Store a reference to the original node
    lString32 nodeIdStr;
    nodeIdStr << fmt::decimal(source->getDataIndex());
    clone->setAttributeValue(LXML_NS_NONE, attr_SrcId, nodeIdStr.c_str());

    if ( source->isText() ) {
        // For text node clones, mark with empty attr_T so that setNodeStyle()
        // can quickly set a dummy style, and for debugging visibility
        clone->setAttributeValue(LXML_NS_NONE, attr_T, U"");
        // These shouldn't need a style, but safer to have one to pass checks
        // of style in various odd places without crashing
        clone->initNodeStyle();
    }
    else if ( source->isElement() ) {
        clone->initNodeStyle();
        // Recursively clone children (including pseudoElem[Before/FirstLetter/After],
        // which get to be styled with the ::first-line style)
        for ( int i = 0; i < source->getChildCount(); i++ ) {
            ldomNode * childSource = source->getChildNode(i);
            cloneNodeRecursively(childSource, clone);
        }
    }
    return clone;
#else
    return NULL;
#endif
}

// Helper function for ::first-line, to recursively copy rendMethod from source nodes to cloneNodes
static void copyRendMethodFromSources(ldomNode * node) {
#if BUILD_LITE!=1
    if ( !node || !node->isElement() )
        return;
    if ( node->getNodeId() == el_cloneNode ) {
        ldomNode * source = node->getCloneNodeSource();
        if ( source ) {
            if ( source->isElement() ) {
                node->setRendMethod( source->getRendMethod() );
                lUInt16 source_node_id = source->getNodeId();
                if ( source_node_id == el_floatBox || source_node_id == el_inlineBox ) {
                    // On these elements, initNodeRendMethod() has reported on them
                    // a few specific styles from their child. But it skips cloneNodes,
                    // and these styles are required for rendering floats and inlineboxes
                    // part of the first line sequence. Let's do the same here.
                    css_style_ref_t source_style = source->getStyle();
                    css_style_ref_t node_style = node->getStyle();
                    css_style_ref_t style( new css_style_rec_t );
                    copystyle(node_style, style);
                    bool style_changed = false;
                    if ( node_style->display != source_style->display ) {
                        style->display = source_style->display;
                        style_changed = true;
                    }
                    if ( source_node_id == el_floatBox && node_style->float_ != source_style->float_ ) {
                        style->float_ = source_style->float_;
                        style_changed = true;
                    }
                    if ( source_node_id == el_inlineBox && !(node_style->vertical_align == source_style->vertical_align) ) {
                        style->vertical_align = source_style->vertical_align;
                        style_changed = true;
                    }
                    if ( style_changed ) {
                        node->setStyle(style);
                    }
                }
            }
            else {
                // Not really needed, but safer, and let's have ~i (inline)
                // rather than ~X (invisible) in writeNodeEx() HTML output.
                node->setRendMethod( erm_inline );
            }
        }
    }
    for ( int i = 0; i < node->getChildCount(); i++ ) {
        copyRendMethodFromSources( node->getChildNode(i) );
    }
#endif
}

/// Get the original node from a cloneNode element (for ::first-line)
/// Returns NULL if this is not a cloneNode or if the original node cannot be found
ldomNode * ldomNode::getCloneNodeSource() const {
#if BUILD_LITE!=1
    if ( !isElement() || getNodeId() != el_cloneNode )
        return NULL;
    lString32 srcId = getAttributeValue(attr_SrcId);
    if ( srcId.empty() )
        return NULL;
    int nodeDataIndex = srcId.atoi();
    if ( nodeDataIndex <= 0 )
        return NULL;
    ldomDocument * doc = getDocument();
    if ( !doc )
        return NULL;
    ldomNode * sourceNode = doc->getTinyNode(nodeDataIndex);
    return sourceNode;
#else
    return NULL;
#endif
}

void ldomNode::ensureFirstLine() {
#if BUILD_LITE!=1
    // This method handles ::first-line pseudo element creation by cloning
    // the paragraph's inner DOM subtree into the pseudoElem[FirstLine].
    // The clones naturally inherit from the ::first-line style, solving
    // the measurement/layout issue.
    //
    // Called at the end of initNodeRendMethod() for erm_final nodes with
    // attr_HasFirstLine, so all boxing (inlineBox, autoBox, etc.) is already
    // done and children have their final rendMethods.
        // Note (but a bit uncertain about this): as this is called at initRendMethod() time,
        // in case of a re-rendering where it happens after the full DOM is styled (unlike
        // in the initial DOM building), we may have set HasFirstLine, which will cause
        // the pseudoElem[FirstLine] to be created below, but its initNodeStyle() won't
        // meet the publisher stylesheets, but only the user-agent stylesheet: if we are
        // unmasking ::first-line (ie. removing "::first-line {display: none}" from style
        // tweaks), we may not meet the original publisher styles, so we won't see
        // them immediately. But as an element was added, the style display hash will change,
        // and we will be proposed to reload the document, which should make things right.

    // Check if we already have a FirstLine pseudoElem child
    // Use getUnboxedFirstChild to find it even if it's been boxed (e.g., in an inlineBox)
    ldomNode * firstLineElem = getUnboxedFirstChild(true, el_pseudoElem);
    if ( firstLineElem && !firstLineElem->hasAttribute(attr_FirstLine) ) {
        firstLineElem = NULL; // Found a pseudoElem, but not FirstLine (e.g., ::before)
    }
    if ( !firstLineElem ) {
        // Create the FirstLine pseudo element as the first child of this element.
        firstLineElem = insertChildElement( 0, LXML_NS_NONE, el_pseudoElem );
        firstLineElem->setAttributeValue(LXML_NS_NONE, attr_FirstLine, U"");
        firstLineElem->initNodeStyle();
    }

    if ( firstLineElem->getStyle()->display == css_d_none ) {
        firstLineElem->setRendMethod(erm_invisible);
        // Don't create cloneNodes
        return;
    }

    // Clone children if the pseudoElem has no cloneNodes yet.
    // If some pseudoElem[Before] is introduced later, we won't get it among
    // our original cloneNode, but as a new element has been added, we will
    // get proposed to reload the document, which should make things right.
    if ( firstLineElem->getChildCount() == 0 ) {
        // Clone all children of this element into firstLineElem
        // Skip the first child (i=1) since it's the firstLineElem itself (possibly boxed)
        for ( int i = 1; i < (int)getChildCount(); i++ ) {
            ldomNode * child = getChildNode(i);
            cloneNodeRecursively(child, firstLineElem);
        }
    }

    // Whether created or already existing, set it erm_inline as not display:none
    firstLineElem->setRendMethod(erm_inline);
    // Copy rendMethods from the original (source) nodes to their clones.
    // Since we're called from initNodeRendMethod() after all boxing is done,
    // the originals have their final rendMethods.
    copyRendMethodFromSources(firstLineElem);
#endif
}


#if BUILD_LITE!=1
static void resetRendMethodToInline( ldomNode * node )
{
    // we shouldn't reset to inline (visible) if display: none
    // (using node->getRendMethod() != erm_invisible seems too greedy and may
    // hide other nodes)
    if (node->getStyle()->display != css_d_none)
        node->setRendMethod(erm_inline);
    else if (node->getDocument()->getDOMVersionRequested() < 20180528) // do that in all cases
        node->setRendMethod(erm_inline);
}

static void resetRendMethodToInvisible( ldomNode * node )
{
    node->setRendMethod(erm_invisible);
}
#endif

void ldomNode::removeChildren( int startIndex, int endIndex )
{
    for ( int i=endIndex; i>=startIndex; i-- ) {
        removeChild(i)->destroy();
    }
}

void ldomNode::autoboxChildren( int startIndex, int endIndex, bool handleFloating )
{
#if BUILD_LITE!=1
    if ( !isElement() )
        return;
    css_style_ref_t style = getStyle();
    bool pre = ( style->white_space >= css_ws_pre_line );
        // (css_ws_pre_line might need special care?)
    int firstNonEmpty = startIndex;
    int lastNonEmpty = endIndex;

    bool hasInline = pre;
    bool hasNonEmptyInline = pre;
    bool hasFloating = false;
    // (Note: did not check how floats inside <PRE> are supposed to work)
    if ( !pre ) {
        while ( firstNonEmpty<=endIndex && getChildNode(firstNonEmpty)->isText() ) {
            if ( !getChildNode(firstNonEmpty)->isWhitespaceText() )
                break;
            firstNonEmpty++;
        }
        while ( lastNonEmpty>=endIndex && getChildNode(lastNonEmpty)->isText() ) {
            if ( !getChildNode(lastNonEmpty)->isWhitespaceText() )
                break;
            lastNonEmpty--;
        }

        for ( int i=firstNonEmpty; i<=lastNonEmpty; i++ ) {
            ldomNode * node = getChildNode(i);
            if ( isInlineNode( node ) ) {
                hasInline = true;
                if ( !hasNonEmptyInline ) {
                    if (node->isText()) {
                        if ( !node->isWhitespaceText() ) {
                            hasNonEmptyInline = true;
                        }
                    }
                    else {
                        if ( handleFloating && isFloatingNode(node) ) {
                            // Ignore floatings
                        }
                        else {
                            hasNonEmptyInline = true;
                            // Note: when not using DO_NOT_CLEAR_OWN_FLOATS, we might
                            // want to be more agressive in the removal of empty
                            // elements, including nested empty elements which would
                            // have no effect on the rendering (eg, some empty <link/>
                            // or <span id="PageNumber123"/>), to avoid having the float
                            // in an autoBox element with nothing else, which would
                            // then be cleared and leave some blank space.
                            // We initially did:
                            //    // For now, assume any inline node with some content
                            //    // (text or other inlines) is non empty.
                            //    if ( node->getChildCount() > 0 )
                            //        hasNonEmptyInline = true;
                            //    else if (node->getNodeId() == el_br) {
                            //        hasNonEmptyInline = true;
                            //    }
                            //    else {
                            //        const css_elem_def_props_t * ntype = node->getElementTypePtr();
                            //        if (ntype && ntype->is_object) // standalone image
                            //            hasNonEmptyInline = true;
                            //    }
                            // and we could even use hasNonEmptyInlineContent() to get
                            // rid of any nested empty elements and be sure to have our
                            // float standalone and be able to have it rendered as block
                            // instead of in an erm_final.
                            //
                            // But this was for edge cases (but really noticable), and it has
                            // become less critical now that we have/ DO_NOT_CLEAR_OWN_FLOATS,
                            // so let's not remove any element from our DOM (those with some
                            // id= attribute might be the target of a link).
                            //
                            // Sample test case in China.EN at the top of the "Politics" section:
                            //   "...</div> <link/> (or any text) <div float>...</div> <div>..."
                            // gets turned into:
                            //   "...</div>
                            //   <autoBoxing>
                            //     <link/> (or any text)
                            //     <floatBox>
                            //       <div float>...</div>
                            //     </floatBox>
                            //   </autoBoxing>
                            //   <div>..."
                            // If the floatbox would be let outside of the autobox, it would
                            // be fine when not DO_NOT_CLEAR_OWN_FLOATS too.
                        }
                    }
                }
            }
            if ( handleFloating && isFloatingNode(node) )
                hasFloating = true;
            if ( hasNonEmptyInline && hasFloating )
                break; // We know, no need to look more
        }
    }

    if ( hasFloating && !hasNonEmptyInline) {
        // only multiple floats with empty spaces in between:
        // remove empty text nodes, and let the floats be blocks, don't autobox
        for ( int i=endIndex; i>=startIndex; i-- ) {
            if ( !isFloatingNode(getChildNode(i)) )
                removeChildren(i, i);
        }
    }
    else if ( hasInline ) { //&& firstNonEmpty<=lastNonEmpty

#ifdef TRACE_AUTOBOX
        CRLog::trace("Autobox children %d..%d of node <%s>  childCount=%d", firstNonEmpty, lastNonEmpty, LCSTR(getNodeName()), getChildCount());

        for ( int i=firstNonEmpty; i<=lastNonEmpty; i++ ) {
            ldomNode * node = getChildNode(i);
            if ( node->isText() )
                CRLog::trace("    text: %d '%s'", node->getDataIndex(), LCSTR(node->getText()));
            else
                CRLog::trace("    elem: %d <%s> rendMode=%d  display=%d", node->getDataIndex(), LCSTR(node->getNodeName()), node->getRendMethod(), node->getStyle()->display);
        }
#endif
        // remove trailing empty
        removeChildren(lastNonEmpty+1, endIndex);

        // inner inline
        ldomNode * abox = insertChildElement( firstNonEmpty, LXML_NS_NONE, el_autoBoxing );
        moveItemsTo( abox, firstNonEmpty+1, lastNonEmpty+1 );
        // remove starting empty
        removeChildren(startIndex, firstNonEmpty-1);
        abox->initNodeStyle();
        if ( !BLOCK_RENDERING_N(this, FLOAT_FLOATBOXES) ) {
            // If we don't want floatBoxes floating, reset them to be
            // rendered inline among inlines
            abox->recurseMatchingElements( resetRendMethodToInline, isNotBoxingInlineBoxNode );
        }
        abox->setRendMethod( erm_final );
    }
    else if ( hasFloating) {
        // only floats, don't autobox them (otherwise the autobox wouldn't be floating)
        // remove trailing empty
        removeChildren(lastNonEmpty+1, endIndex);
        // remove starting empty
        removeChildren(startIndex, firstNonEmpty-1);
    }
    else {
        // only empty items: remove them instead of autoboxing
        removeChildren(startIndex, endIndex);
    }
#endif
}

bool ldomNode::cleanIfOnlyEmptyTextInline( bool handleFloating )
{
#if BUILD_LITE!=1
    if ( false && getDocument()->hasCacheFile() ) // (20200626: this is no longer an issue)
        // We can't remove anything if there is a cache file
        return false;
    if ( !isElement() )
        return false;
    css_style_ref_t style = getStyle();
    if ( style->white_space >= css_ws_pre )
        return false; // Don't mess with PRE (css_ws_pre_line might need special care?)
    // We return false as soon as we find something non text, or text non empty
    int i = getChildCount()-1;
    for ( ; i>=0; i-- ) {
        ldomNode * node = getChildNode(i);
        if ( node->isText() ) {
            if ( !node->isWhitespaceText() ) {
                return false;
            }
        }
        else if ( handleFloating && isFloatingNode(node) ) {
            // Ignore floatings
        }
        else { // non-text non-float element
            return false;
        }
    }
    // Ok, only empty text inlines, with possible floats
    i = getChildCount()-1;
    for ( ; i>=0; i-- ) {
        // With the tests done above, we just need to remove text nodes
        if ( getChildNode(i)->isText() ) {
            removeChildren(i, i);
        }
    }
    return true;
#else
    return false;
#endif
}

/// returns true if element has inline content (non empty text, images, <BR>)
bool ldomNode::hasNonEmptyInlineContent( bool ignoreFloats )
{
    if ( getRendMethod() == erm_invisible ) {
        return false;
    }
    if ( ignoreFloats && BLOCK_RENDERING_N(this, FLOAT_FLOATBOXES) && getStyle()->float_ > css_f_none ) {
        return false;
    }
    // With some other bool param, we might want to also check for
    // padding top/bottom (and height if check ENSURE_STYLE_HEIGHT)
    // if these will introduce some content.
    if ( isText() ) {
        return !isWhitespaceText();
    }
    if (getNodeId() == el_br) {
        return true;
    }
    if ( isImage() ) { // standalone image
        return true;
    }
    for ( int i=0; i<(int)getChildCount(); i++ ) {
        if ( getChildNode(i)->hasNonEmptyInlineContent() ) {
            return true;
        }
    }
    return false;
}

#if BUILD_LITE!=1
static void detectChildTypes( ldomNode * parent, bool & hasBlockItems, bool & hasInline,
                    bool & hasInternalTableItems, bool & hasFloating, bool detectFloating=false )
{
    hasBlockItems = false;
    hasInline = false;
    hasFloating = false;
    if ( parent->getNodeId() == el_pseudoElem ) {
        // pseudoElem (generated from CSS ::before and ::after), will have
        // some (possibly empty) plain text content.
        hasInline = true;
        return; // and it has no children
    }
    int len = parent->getChildCount();
    for ( int i=len-1; i>=0; i-- ) {
        ldomNode * node = parent->getChildNode(i);
        if ( !node->isElement() ) {
            // text
            hasInline = true;
        }
        else if ( detectFloating && node->getStyle()->float_ > css_f_none ) {
            hasFloating = true;
        }
        else {
            // element
            int d = node->getStyle()->display;
            int m = node->getRendMethod();
            if ( d==css_d_none || m==erm_invisible )
                continue;
            if ( m==erm_inline ) { //d==css_d_inline || d==css_d_run_in
                hasInline = true;
            } else {
                hasBlockItems = true;
                // (Table internal elements are all block items in the context
                // where hasBlockItems is used, so account for them in both)
                if ( ( d > css_d_table && d <= css_d_table_caption ) || ( m > erm_table ) ) {
                    hasInternalTableItems = true;
                }
            }
        }
    }
}

// Generic version of autoboxChildren() without any specific inline/block checking,
// accepting any element id (from the enum el_*, like el_div, el_tabularBox) as
// the wrapping element.
ldomNode * ldomNode::boxWrapChildren( int startIndex, int endIndex, lUInt16 elementId )
{
    if ( !isElement() )
        return NULL;
    css_style_ref_t style = getStyle();
    bool pre = ( style->white_space >= css_ws_pre_line );

    int firstNonEmpty = startIndex;
    int lastNonEmpty = endIndex;
    if (!pre) {
        while ( firstNonEmpty<=endIndex && getChildNode(firstNonEmpty)->isText() ) {
            if ( !getChildNode(firstNonEmpty)->isWhitespaceText() )
                break;
            firstNonEmpty++;
        }
        while ( lastNonEmpty>=endIndex && getChildNode(lastNonEmpty)->isText() ) {
            if ( !getChildNode(lastNonEmpty)->isWhitespaceText() )
                break;
            lastNonEmpty--;
        }
    }

    // printf("boxWrapChildren %d>%d | %d<%d\n", startIndex, firstNonEmpty, lastNonEmpty, endIndex);
    if ( firstNonEmpty<=lastNonEmpty ) {
        // remove trailing empty
        removeChildren(lastNonEmpty+1, endIndex);
        // create wrapping container
        ldomNode * box = insertChildElement( firstNonEmpty, LXML_NS_NONE, elementId );
        moveItemsTo( box, firstNonEmpty+1, lastNonEmpty+1 );
        // remove starting empty
        removeChildren(startIndex, firstNonEmpty-1);
        return box;
    }
    else {
        // Only empty items: remove them instead of box wrapping them
        removeChildren(startIndex, endIndex);
        return NULL;
    }
}

// Uncomment to debug COMPLETE_INCOMPLETE_TABLES tabularBox wrapping
// #define DEBUG_INCOMPLETE_TABLE_COMPLETION

// init table element render methods
// states: 0=table, 1=colgroup, 2=rowgroup, 3=row, 4=cell
// returns table cell count
// When BLOCK_RENDERING_COMPLETE_INCOMPLETE_TABLES, we follow rules from
// the sections "Generate missing child wrappers" and "Remove irrelevant
// boxes" in:
//   https://www.w3.org/TR/CSS22/tables.html#anonymous-boxes
//   https://www.w3.org/TR/css-tables-3/#fixup (clearer than previous one)
// and we wrap unproper children in a tabularBox element.
int initTableRendMethods( ldomNode * enode, int state )
{
    //main node: table
    if ( state==0 && ( enode->getStyle()->display==css_d_table ||
                       enode->getStyle()->display==css_d_inline_table ||
                      (enode->getStyle()->display==css_d_inline_block && enode->getNodeId()==el_table) ) ) {
        enode->setRendMethod( erm_table );
    }
    int cellCount = 0; // (returned, but not used anywhere)
    int cnt = enode->getChildCount();
    int i;
    int first_unproper = -1; // keep track of consecutive unproper children that
    int last_unproper = -1;  // must all be wrapped in a single wrapper
    ldomNode * prev_whitespace = NULL; // white space only node, handling depends on surrounding
    for (i=0; i<cnt; i++) {
        ldomNode * child = enode->getChildNode( i );
        css_display_t d;
        // Whitespace only text node around table elements may have been stripped
        // out by the XML parsers, or removed or ignored by initNodeRendMethod(),
        // but in some cases, it may have been kept and even autoBoxed (i.e. when
        // the table has "white-space: pre").
        // Depending on their surrounding, these whitespace nodes should be ignored
        // here when at start or end, or solely between 2 table sub elements (even
        // if white-space:pre) and by the table rendering algorithm - or should be
        // kept when near unproper children and should be wrapped with them.
        bool is_whitespace = false;
        if ( child->isElement() ) {
            d = child->getStyle()->display;
            if ( child->getNodeId() == el_autoBoxing && child->getChildCount() == 1 && child->getChildNode(0)->isText()) {
                // A text node wrapped in an <autoBoxing> because it was surrounded
                // by non-inline elements (the other table subelements)
                if ( child->getChildNode(0)->isWhitespaceText() ) {
                    is_whitespace = true;
                }
            }
        }
        else { // text node
            d = css_d_inline;
            // Most text around table sub elements should have been stripped
            // by the XML parsers, but we may see some when completing
            // incomplete tables or when white-space:pre, or in case of
            // style changes (inline > table) after a book has been loaded.
            if ( child->isWhitespaceText() ) {
                is_whitespace = true;
            }
        }
        bool is_last = (i == cnt-1);
        bool is_proper = false;
        if ( state==0 ) { // in table
            if ( d==css_d_table_row ) {
                child->setRendMethod( erm_table_row );
                cellCount += initTableRendMethods( child, 3 ); // > row
                is_proper = true;
            }
            else if ( d==css_d_table_row_group ) {
                child->setRendMethod( erm_table_row_group );
                cellCount += initTableRendMethods( child, 2 ); // > rowgroup
                is_proper = true;
            }
            else if ( d==css_d_table_header_group ) {
                child->setRendMethod( erm_table_header_group );
                cellCount += initTableRendMethods( child, 2 ); // > rowgroup
                is_proper = true;
            }
            else if ( d==css_d_table_footer_group ) {
                child->setRendMethod( erm_table_footer_group );
                cellCount += initTableRendMethods( child, 2 ); // > rowgroup
                is_proper = true;
            }
            else if ( d==css_d_table_column_group ) {
                child->setRendMethod( erm_table_column_group );
                cellCount += initTableRendMethods( child, 1 ); // > colgroup
                is_proper = true;
            }
            else if ( d==css_d_table_column ) {
                child->setRendMethod( erm_table_column );
                is_proper = true;
            }
            else if ( d==css_d_table_caption ) {
                child->setRendMethod( erm_final );
                is_proper = true;
            }
            else if ( d==css_d_none ) {
                child->setRendMethod( erm_invisible );
                is_proper = true;
            }
            else if ( child->getNodeId()==el_tabularBox ) {
                // Most probably added by us in a previous rendering
                #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                    printf("initTableRendMethods(0): (reused)wrapping unproper > row\n");
                #endif
                child->setRendMethod( erm_table_row );
                cellCount += initTableRendMethods( child, 3 ); // > row
                is_proper = true;
            }
        }
        else if ( state==2 ) { // in rowgroup
            if ( d==css_d_table_row ) {
                child->setRendMethod( erm_table_row );
                cellCount += initTableRendMethods( child, 3 ); // > row
                is_proper = true;
            }
            else if ( d==css_d_none ) {
                child->setRendMethod( erm_invisible );
                is_proper = true;
            }
            else if ( child->getNodeId()==el_tabularBox ) {
                // Most probably added by us in a previous rendering
                #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                    printf("initTableRendMethods(2): (reused)wrapping unproper > row\n");
                #endif
                child->setRendMethod( erm_table_row );
                cellCount += initTableRendMethods( child, 3 ); // > row
                is_proper = true;
            }
        }
        else if ( state==3 ) { // in row
            if ( d==css_d_table_cell ) {
                // This will set the rend method of the cell to either erm_block
                // or erm_final, depending on its content.
                child->initNodeRendMethod();
                cellCount++;
                is_proper = true;
            }
            else if ( d==css_d_none ) {
                child->setRendMethod( erm_invisible );
                is_proper = true;
            }
            else if ( child->getNodeId()==el_tabularBox ) {
                // Most probably added by us in a previous rendering
                #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                    printf("initTableRendMethods(3): (reused)wrapping unproper > cell\n");
                #endif
                // This will set the rend method of the cell to either erm_block
                // or erm_final, depending on its content.
                child->initNodeRendMethod();
                cellCount++;
                is_proper = true;
            }
        }
        else if ( state==1 ) { // in colgroup
            if ( d==css_d_table_column ) {
                child->setRendMethod( erm_table_column );
                is_proper = true;
            }
            else {
                // No need to tabularBox invalid colgroup children:
                // they are not rendered, and should be considered
                // as if display: none.
                child->setRendMethod( erm_invisible );
                is_proper = true;
            }
        }
        else { // shouldn't be reached
            crFatalError(151, "initTableRendMethods state unexpected");
            // child->setRendMethod( erm_final );
        }

        if ( is_whitespace && prev_whitespace ) {
            // consecutive whitespaces: both become unproper
            is_proper = false;
            if ( first_unproper < 0 )
                first_unproper = i-1;
            is_whitespace = false;
            prev_whitespace = NULL;
        }
        if ( is_whitespace ) {
            if ( first_unproper >= 0 ) {
                // already some unproper, keep this whitespace with it/them
                is_proper = false;
            }
            else {
                // either first node, or following a proper
                is_proper = true; // don't handle it until we see what comes next
                if ( i == cnt-1 ) { // last (or single) node: nothing comes next
                    child->setRendMethod( erm_invisible );
                }
                else {
                    prev_whitespace = child; // remember it for later
                }
            }
        }
        else if ( prev_whitespace ) {
            if ( is_proper ) {
                // whitespace between 2 proper: does not need to be wrapped
                prev_whitespace->setRendMethod( erm_invisible );
            }
            else {
                // unproper, bring prev whitespace into this set of unpropers
                if ( first_unproper < 0 )
                    first_unproper = i-1;
            }
            prev_whitespace = NULL;
        }

        // Check and deal with unproper children
        if ( !is_proper ) { // Unproper child met
            // printf("initTableRendMethods(%d): child %d is unproper\n", state, i);
            // (20200626: not doing it when hasCacheFile() is no longer an issue)
            lUInt32 rend_flags = enode->getDocument()->getRenderBlockRenderingFlags();
            if ( BLOCK_RENDERING(rend_flags, COMPLETE_INCOMPLETE_TABLES) && !(false && enode->getDocument()->hasCacheFile()) ) {
                // We can insert a tabularBox element to wrap unproper elements
                last_unproper = i;
                if (first_unproper < 0)
                    first_unproper = i;
            }
            else {
                if ( BLOCK_RENDERING(rend_flags, COMPLETE_INCOMPLETE_TABLES) && (false && enode->getDocument()->hasCacheFile()) ) {
                    enode->getDocument()->setBoxingWishedButPreventedByCache();
                }
                // Asked to not complete incomplete tables, or we can't insert
                // tabularBox elements anymore
                if ( !BLOCK_RENDERING(rend_flags, ENHANCED) ) {
                    // Legacy behaviour was to just make invisible internal-table
                    // elements that were not found in their proper internal-table
                    // container, but let other non-internal-table elements be
                    // (which might be rendered and drawn quite correctly when
                    // they are erm_final/erm_block, but won't be if erm_inline).
                    if ( d > css_d_table ) {
                        child->setRendMethod( erm_invisible );
                    }
                }
                else {
                    // When in enhanced mode, we let the ones that could
                    // be rendered and drawn quite correctly be. But we'll
                    // have the others drawn as erm_killed, showing a small
                    // symbol so users know some content is missing.
                    if ( d > css_d_table || d <= css_d_inline ) {
                        child->setRendMethod( erm_killed );
                    }
                    // Note that there are other situations where some content
                    // would not be shown when !COMPLETE_INCOMPLETE_TABLES, and
                    // for which we are not really able to set some node as
                    // erm_killed (for example, with TABLE > TABLE, the inner
                    // one will be rendered, but the outer one would have
                    // a height=0, and so the inner content will overflow
                    // its container and will not be drawn...)
                }
            }
        }
        if ( first_unproper >= 0 && (is_proper || is_last) ) {
            // We met unproper children, but we now have a proper child, or we're done:
            // wrap all these consecutive unproper nodes inside a single tabularBox
            // element with the proper rendering method.
            #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                printf("initTableRendMethods(%d): wrapping unproper %d>%d\n",
                            state, first_unproper, last_unproper);
            #endif
            if ( is_last && last_unproper < 0 ) { // (may happen with old gDOMVersionRequested)
                last_unproper = cnt-1;
            }
            int elems_removed = last_unproper - first_unproper + 1;
            ldomNode * tbox = enode->boxWrapChildren(first_unproper, last_unproper, el_tabularBox);
            if ( tbox && !tbox->isNull() ) {
                elems_removed -= 1; // tabularBox added
                if ( state==0 || state==2 ) { // in table or rowgroup
                    // No real need to store the style as an attribute: it would
                    // be remembered and re-used when styles change, and just
                    // setting the appropriate rendering method is all that is
                    // needed for rendering after this.
                    // tbox->setAttributeValue(LXML_NS_NONE, attr_style, U"display: table-row");
                    tbox->setAttributeValue(LXML_NS_NONE, attr_T, U"MissingChildRow");
                    tbox->initNodeStyle();
                    tbox->setRendMethod( erm_table_row );
                    cellCount += initTableRendMethods( tbox, 3 ); // > row
                }
                else if ( state==3 ) { // in row: tbox is a table cell
                    tbox->setAttributeValue(LXML_NS_NONE, attr_T, U"MissingChildCell");
                    tbox->initNodeStyle();
                    // This will set the rend method of the cell to either erm_block
                    // or erm_final, depending on its content.
                    tbox->initNodeRendMethod();
                    cellCount++;
                }
                else if ( state==1 ) { // should not happen, see above
                    tbox->setAttributeValue(LXML_NS_NONE, attr_T, U"MissingChildColumn");
                    tbox->initNodeStyle();
                    tbox->setRendMethod( erm_table_column );
                }
                if ( state != 3 ) {
                    // We may have included in the wrap whitespace-only text nodes,
                    // that are irrelevant to the table rendering algorithm.
                    // But on a next re-rendering, when initNodeRendMethod() will
                    // meet this tabularBox as initially a regular block element,
                    // it may want to autoboxChildren() these inline text elements
                    // mixed among other table elements or tabularBoxes, which
                    // would autobox them and cause a style hash mismatch.
                    // So, autobox them now.
                    int tbcnt = tbox->getChildCount();
                    for (int j=0; j<tbcnt; j++) {
                        if ( tbox->getChildNode(j)->isText() ) {
                            ldomNode * abox = tbox->boxWrapChildren(j, j, el_autoBoxing);
                            if ( abox && !abox->isNull() ) {
                                abox->initNodeStyle();
                                abox->setRendMethod(erm_invisible);
                            }
                        }
                    }
                }
                tbox->persist();
            }
            // If tbox is NULL, all unproper have been removed, and no element added
            if (is_last)
                break;
            // Account for what's been removed in our loop index and end
            i -= elems_removed;
            cnt -= elems_removed;
            first_unproper = -1;
            last_unproper = -1;
        }
        child->persist();
    }
    // if ( state==0 ) {
    //     dumpRendMethods( enode, cs32("   ") );
    // }
    return cellCount;
}

bool hasInvisibleParent( ldomNode * node )
{
    for ( ; !node->isRoot(); node = node->getParentNode() )
        if ( node->getStyle()->display==css_d_none )
            return true;
    return false;
}

bool ldomNode::isFloatingBox() const
{
    // BLOCK_RENDERING_FLOAT_FLOATBOXES is what triggers rendering
    // the floats floating. They are wrapped in a floatBox, possibly
    // not floating, when BLOCK_RENDERING_WRAP_FLOATS.
    if ( BLOCK_RENDERING_N(this, FLOAT_FLOATBOXES) && getNodeId() == el_floatBox
                && getStyle()->float_ > css_f_none)
        return true;
    return false;
}

/// is node an inlineBox that has not been re-inlined by having
/// its child no more inline-block/inline-table
bool ldomNode::isBoxingInlineBox() const
{
    // BLOCK_RENDERING_BOX_INLINE_BLOCKS) is what ensures inline-block
    // are boxed and rendered as an inline block, but we may have them
    // wrapping a node that is no more inline-block (when some style
    // tweaks have changed the display: property).
    if ( getNodeId() == el_inlineBox && BLOCK_RENDERING_N(this, BOX_INLINE_BLOCKS) ) {
        if (getChildCount() == 1) {
            css_display_t d = getChildNode(0)->getStyle()->display;
            if (d == css_d_inline_block || d == css_d_inline_table) {
                return true;
            }
            // Also if this box parent is <ruby> and if what this inlineBox
            // contains (probably a rubyBox) is being rendered as erm_table
            if ( getChildNode(0)->getRendMethod() == erm_table && getParentNode()
                        && getParentNode()->getStyle()->display == css_d_ruby ) {
                return true;
            }
            return isEmbeddedBlockBoxingInlineBox(true); // avoid rechecking what we just checked
        }
    }
    return false;
}

/// is node an inlineBox that wraps a bogus embedded block (not inline-block/inline-table)
/// can be called with inline_box_checks_done=true when isBoxingInlineBox() has already
/// been called to avoid rechecking what is known
bool ldomNode::isEmbeddedBlockBoxingInlineBox(bool inline_box_checks_done) const
{
    if ( !inline_box_checks_done ) {
        if ( getNodeId() != el_inlineBox || !BLOCK_RENDERING_N(this, BOX_INLINE_BLOCKS) )
            return false;
        if (getChildCount() != 1)
            return false;
        css_display_t d = getChildNode(0)->getStyle()->display;
        if (d == css_d_inline_block || d == css_d_inline_table) {
            return false; // regular boxing inlineBox
        }
        if ( getChildNode(0)->getRendMethod() == erm_table && getParentNode()
                    && getParentNode()->getStyle()->display == css_d_ruby ) {
            return false; // inlineBox wrapping a rubyBox as a child of <ruby>
        }
    }
    if ( hasAttribute( attr_T ) ) { // T="EmbeddedBlock"
            // (no other possible value yet, no need to compare strings)
        int cm = getChildNode(0)->getRendMethod();
        if ( cm == erm_inline || cm == erm_invisible || cm == erm_killed )
            return false; // child has been reset to inline
        return true;
    }
    return false;
}

void ldomNode::initNodeRendMethod()
{
    // This method is called when re-rendering, but also while
    // initially loading a document.
    // On initial loading:
    //   A node's style is defined when the node element XML tag
    //   opening is processed (by lvrend.cpp setNodeStyle() which
    //   applies inheritance from its parent, which has
    //   already been parsed).
    //   This method is called when the node element XML tag is
    //   closed, so all its children are known, have styles, and
    //   have had this method called on them.
    // On re-rendering:
    //   Styles are first applied recursively, parents first (because
    //   of inheritance).
    //   This method is then called thru initNodeRendMethodRecursive(), so
    //   from deepest children up to their parents up to the root node.
    // So, this method should decide how this node is going to be
    // rendered (inline, block containing other blocks, or final block
    // containing only inlines), only from the node's own style, and
    // from the styles and rendering methods of its children.
    if ( !isElement() )
        return;
    if ( isRoot() ) {
        setRendMethod(erm_block);
        return;
    }
    if ( getNodeId()==el_cloneNode ) {
        // Invisible for now, these will be later updated with the value from source
        // when we meet/create the pseudoElem[FirstLine] that contains them.
        setRendMethod(erm_invisible);
        return;
    }

    // DEBUG TEST
    // if ( getParentNode()->getChildIndex( getDataIndex() )<0 ) {
    //     CRLog::error("Invalid parent->child relation for nodes %d->%d", getParentNode()->getDataIndex(), getDataIndex() );
    // }
    // if ( getNodeName() == "image" ) {
    //     CRLog::trace("Init log for image");
    // }

    // Needed if COMPLETE_INCOMPLETE_TABLES, so have it updated along
    // the way to avoid an extra loop for checking if we have some.
    bool hasInternalTableItems = false;

    int d = getStyle()->display;
    lUInt32 rend_flags = getDocument()->getRenderBlockRenderingFlags();

    if ( getNodeId()==el_svg ) {
        // Be sure all elements inside <svg> are considered inline (if because
        // of publisher styles they got boxed, these added internal elements
        // shouldn't bother LunaSVG which will just ignore them).
        recurseElements( resetRendMethodToInline );
        if ( getParentNode()->isRoot() ) {
            // SVG image handled as a document: make it horizontally centered
            // (we could have it also vertically centered by setting a style
            // to the <svg style="width: 100vw; height: 100vh">, but this
            // would "hide" its original size (would it really matter ?)
            setRendMethod(erm_inline);
            int pos = getNodeIndex();
            ldomNode * abox = getParentNode()->insertChildElement( pos, LXML_NS_NONE, el_autoBoxing );
            getParentNode()->moveItemsTo( abox, pos+1, pos+1 );
            abox->setAttributeValue(LXML_NS_NONE, attr_style, U"text-align: center");
            abox->initNodeStyle();
            abox->setRendMethod( erm_final );
            return;
        }
    }
    if ( isImage() ) {
        // <object> can have inner content (others shouldn't, but we may get bad wild
        // content): be sure to make it invisible (otherwise, their rendering methods set
        // up to now could influence the rendering method of this element, possibly making
        // it not erm_final nor erm_inline and so not shown)
        recurseElements( resetRendMethodToInvisible );
    }

    if ( hasInvisibleParent(this) ) { // (should be named isInvisibleOrHasInvisibleParent())
        // Note: we could avoid that up-to-root-node walk for each node
        // by inheriting css_d_none in setNodeStyle(), and just using
        // "if ( d==css_d_none )" instead of hasInvisibleParent(this).
        // But not certain this would have no side effect, and some
        // quick tests show no noticeable change in rendering timing.
        //
        //recurseElements( resetRendMethodToInvisible );
        setRendMethod(erm_invisible);
    } else if ( d==css_d_inline ) {
        // Used to be: an inline parent resets all its children to inline
        //   (so, if some block content is erroneously wrapped in a SPAN, all
        //   the content became inline...), except, depending on what's enabled:
        //   - nodes with float: which can stay block among inlines
        //   - the inner content of inlineBoxes (the inlineBox is already inline)
        //   recurseMatchingElements( resetRendMethodToInline, isNotBoxWrappingNode );
        //
        // But we don't want to "reset all its children to inline" when a bogus
        // spurious block element happens to be inside some inline one, as this
        // can be seen happening (<small> multiple <p>...</small>).
        // So, when BOX_INLINE_BLOCKS is enabled, we wrap such block elements inside
        // a <inlineBox> element, nearly just like if it were "display: inline-block",
        // with a few tweaks in its rendering (see below).
        // Or, if it contains only block elements, and empty text nodes, we can just
        // set this inline element to be erm_block.
        //
        // Some discussions about that "block inside inline" at:
        //   https://github.com/w3c/csswg-drafts/issues/1477
        //   https://stackoverflow.com/questions/1371307/displayblock-inside-displayinline
        //
        if ( !BLOCK_RENDERING(rend_flags, BOX_INLINE_BLOCKS) ) {
            // No support for anything but inline elements, and possibly embedded floats
            recurseMatchingElements( resetRendMethodToInline, isNotBoxWrappingNode );
        }
        else if ( !isNotBoxWrappingNode(this) ) {
            // If this node is already a box wrapping node (active floatBox or inlineBox,
            // possibly a <inlineBox T="EmbeddedBlock"> created here in a previous
            // rendering), just set it to erm_inline.
            setRendMethod(erm_inline);
        }
        else {
            // Set this inline element to be erm_inline, and look at its children
            setRendMethod(erm_inline);
            // Quick scan first, before going into more checks if needed
            bool has_block_nodes = false;
            bool has_inline_nodes = false;
            for ( int i=0; i < getChildCount(); i++ ) {
                ldomNode * child = getChildNode( i );
                if ( !child->isElement() ) // text node
                    continue;
                int cm = child->getRendMethod();
                if ( cm == erm_inline ) {
                    has_inline_nodes = true; // We won't be able to make it erm_block
                    continue;
                }
                if ( cm == erm_invisible || cm == erm_killed )
                    continue;
                if ( !isNotBoxWrappingNode( child ) ) {
                    // This child is already wrapped by a floatBox or inlineBox
                    continue;
                }
                has_block_nodes = true;
                if ( has_inline_nodes )
                    break; // we know enough
            }
            if ( has_block_nodes ) {
                bool has_non_empty_text_nodes = false;
                bool do_wrap_blocks = true;
                if ( !has_inline_nodes ) {
                    // No real inline nodes. Inspect each text node to see if they
                    // are all empty text.
                    for ( int i=0; i < getChildCount(); i++ ) {
                        if ( getChildNode(i)->isText() ) {
                            if ( !getChildNode(i)->isWhitespaceText() ) {
                                has_non_empty_text_nodes = true;
                                break;
                            }
                        }
                    }
                    if ( !has_non_empty_text_nodes ) {
                        // We can be a block wrapper (renderBlockElementEnhanced/Legacy will
                        // skip empty text nodes, no need to remove them)
                        setRendMethod(erm_block);
                        do_wrap_blocks = false;
                    }
                }
                if ( do_wrap_blocks ) {
                    // We have a mix of inline nodes or non-empty text, and block elements:
                    // wrap each block element in a <inlineBox T="EmbeddedBlock">.
                    for ( int i=getChildCount()-1; i >=0; i-- ) {
                        ldomNode * child = getChildNode( i );
                        if ( !child->isElement() ) // text node
                            continue;
                        int cm = child->getRendMethod();
                        if ( cm == erm_inline || cm == erm_invisible || cm == erm_killed )
                            continue;
                        if ( !isNotBoxWrappingNode( child ) )
                            continue;
                        // This child is erm_block or erm_final (or some other erm_table like rend method).
                        // It will be inside a upper erm_final
                        // Wrap this element into an inlineBox, just as if it was display:inline-block,
                        // with a few differences that will be handled by lvrend.cpp/lvtextfm.cpp:
                        // - it should behave like if it has width: 100%, so preceeding
                        //   and following text/inlines element will be on their own line
                        // - the previous line should not be justified
                        // - in the matter of page splitting, lines (as they are 100%-width) should
                        //   be forwarded to the parent flow/context
                        if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                            getDocument()->setBoxingWishedButPreventedByCache();
                            // If we can't insert new elements, fallback to behaviour of resetting
                            // it to inline
                            child->setRendMethod( erm_inline );
                        }
                        else {
                            // Remove any preceeding or following empty text nodes (there can't
                            // be consecutive text nodes) so we don't get spurious empty lines.
                            if ( i < getChildCount()-1 && getChildNode(i+1)->isText() ) {
                                if ( getChildNode(i+1)->isWhitespaceText() ) {
                                    removeChildren(i+1, i+1);
                                }
                            }
                            if ( i > 0 && getChildNode(i-1)->isText() ) {
                                if ( getChildNode(i-1)->isWhitespaceText() ) {
                                    removeChildren(i-1, i-1);
                                    i--; // update our position
                                }
                            }
                            ldomNode * ibox = insertChildElement( i, LXML_NS_NONE, el_inlineBox );
                            moveItemsTo( ibox, i+1, i+1 ); // move this child from 'this' into ibox
                            // Mark this inlineBox so we can handle its pecularities
                            ibox->setAttributeValue(LXML_NS_NONE, attr_T, U"EmbeddedBlock");
                            setNodeStyle( ibox, getStyle(), getFont() );
                            ibox->setRendMethod( erm_inline );
                            ibox->persist();
                        }
                    }
                }
            }
        }
    } else if ( d==css_d_ruby ) {
        // This will be dealt in a big section below. For now, reset everything
        // to inline as ruby is only allowed to contain inline content.
        // We don't support the newer display: values like ruby-base, ruby-text...,
        // but only "display: ruby" which is just set on the <ruby> element
        // (which allows us to have it reset back to "display: inline" if we
        // don't wan't ruby support).
        //   recurseElements( resetRendMethodToInline );
        // Or may be not: looks like we can support <ruby> inside <ruby>,
        // so allow that; and probably anything nested, as we'll handle
        // that just like a table cell content.
        setRendMethod(erm_inline);
    } else if ( d==css_d_run_in ) {
        // runin
        //CRLog::trace("switch all children elements of <%s> to inline", LCSTR(getNodeName()));
        recurseElements( resetRendMethodToInline );
        setRendMethod(erm_inline);
    } else if ( d==css_d_list_item_legacy ) {
        // list item (no more used, obsolete rendering method)
        setRendMethod(erm_final);
    } else if ( d==css_d_table ) {
        // table: this will "Generate missing child wrappers" if needed
        initTableRendMethods( this, 0 );
        // Not sure if we should do the same for the other css_d_table_* and
        // call initTableRendMethods(this, 1/2/3) so that the "Generate missing
        // child wrappers" step is done before the "Generate missing parents" step
        // we might be doing below - to conform to the order of steps in the specs.
    } else if ( d==css_d_inline_table && ( BLOCK_RENDERING(rend_flags, COMPLETE_INCOMPLETE_TABLES) || getNodeId()==el_table ) ) {
        // Only if we're able to complete incomplete tables, or if this
        // node is itself a <TABLE>. Otherwise, fallback to the following
        // catch-all 'else' and render its content as block.
        //   (Note that we should skip that if the node is an image, as
        //   initTableRendMethods() would not be able to do anything with
        //   it as it can't add children to an IMG. Hopefully, the specs
        //   say replaced elements like IMG should not have table-like
        //   display: values - which setNodeStyle() ensures.)
        // Any element can have "display: inline-table", and if it's not
        // a TABLE, initTableRendMethods() will complete/wrap it to make
        // it possibly the single cell of a TABLE. This should naturally
        // ensure all the differences between inline-block and inline-table.
        // https://stackoverflow.com/questions/19352072/what-is-the-difference-between-inline-block-and-inline-table/19352149#19352149
        initTableRendMethods( this, 0 );
        // Note: if (d==css_d_inline_block && getNodeId()==el_table), we
        // should NOT call initTableRendMethods()! It should be rendered
        // as a block, and if its children are actually TRs, they will be
        // wrapped in a "missing parent" tabularBox wrapper that will
        // have initTableRendMethods() called on it.
    } else {
        // block or final
        // remove last empty space text nodes
        bool hasBlockItems = false;
        bool hasInline = false;
        bool hasFloating = false;
        // Floating nodes, thus block, are accounted apart from inlines
        // and blocks, as their behaviour is quite specific.
        // - When !PREPARE_FLOATBOXES, we just don't deal specifically with
        //   floats, for a rendering more similar to legacy rendering: SPANs
        //   with float: will be considered as non-floating inline, while
        //   DIVs with float: will be considered as block elements, possibly
        //   causing autoBoxing of surrounding content with only inlines.
        // - When PREPARE_FLOATBOXES (even if !FLOAT_FLOATBOXES), we do prepare
        //   floats and floatBoxes to be consistent, ready to be floating, or
        //   not and flat (with a rendering possibly not similar to legacy),
        //   without any display hash mismatch (so that toggling does not
        //   require a full reloading). SPANs and DIVs with float: mixed with
        //   inlines will be considered as inline when !FLOAT_FLOATBOXES, to
        //   avoid having autoBoxing elements that would mess with a correct
        //   floating rendering.
        // Note that FLOAT_FLOATBOXES requires having PREPARE_FLOATBOXES.
        bool handleFloating = BLOCK_RENDERING(rend_flags, PREPARE_FLOATBOXES);

        detectChildTypes( this, hasBlockItems, hasInline, hasInternalTableItems, hasFloating, handleFloating );
        if ( isImage() ) {
            // No reason to erm_invisible an image !
            // And it has to be erm_final to be drawn (or set to erm_inline
            // by some upper node).
            // (Note that setNodeStyle() made sure an image can't be
            // css_d_inline_table/css_d_table*, as per specs.)
            setRendMethod( erm_final );
            /* used to be:
            switch ( d )
            {
            case css_d_block:
            case css_d_list_item_block:
            case css_d_inline:
            case css_d_inline_block:
            case css_d_inline_table:
            case css_d_run_in:
                setRendMethod( erm_final );
                break;
            default:
                //setRendMethod( erm_invisible );
                recurseElements( resetRendMethodToInvisible );
                break;
            }
            */
        } else if ( hasBlockItems && !hasInline ) {
            // only blocks (or floating blocks) inside
            setRendMethod( erm_block );
        } else if ( !hasBlockItems && hasInline ) {
            // only inline (with possibly floating blocks that will
            // be dealt with by renderFinalBlock)
            if ( hasFloating ) {
                // If all the inline elements are empty space, we may as well
                // remove them and have our floats contained in a erm_block
                if ( cleanIfOnlyEmptyTextInline(true) ) {
                    setRendMethod( erm_block );
                }
                else {
                    if ( !BLOCK_RENDERING(rend_flags, FLOAT_FLOATBOXES) ) {
                        // If we don't want floatBoxes floating, reset them to be
                        // rendered inline among inlines
                        recurseMatchingElements( resetRendMethodToInline, isNotBoxingInlineBoxNode );
                    }
                    setRendMethod( erm_final );
                }
            }
            else {
                setRendMethod( erm_final );
            }
        } else if ( !hasBlockItems && !hasInline ) {
            // nothing (or only floating blocks)
            // (don't ignore it as it might be some HR with borders/padding,
            // even if no content)
            setRendMethod( erm_block );
            // Except for the peculiar case of an empty list item with list-style-position:inside:
            // we need to show the marker, and this can be more easily done (without the need for
            // adding any specific code) if set erm_final
            if ( d == css_d_list_item_block && getStyle()->list_style_position == css_lsp_inside ) {
                setRendMethod( erm_final );
            }
        } else if ( hasBlockItems && hasInline ) {
            // Mixed content of blocks and inline elements:
            // the consecutive inline elements should be considered part
            // of an anonymous block element - non-anonymous for crengine,
            // as we create a <autoBoxing> element and add it to the DOM),
            // taking care of ignoring unvaluable inline elements consisting
            // of only spaces.
            //   Note: when there are blocks, inlines and floats mixed, we could
            //   choose to let the floats be blocks, or include them with the
            //   surrounding inlines into an autoBoxing:
            //   - blocks: they will just be footprints (so, only 2 squares at
            //   top left and right) over the inline/final content, and when
            //   there are many, the text may not wrap fully around the floats...
            //   - with inlines: they will wrap fully, but if the text is short,
            //   the floats will be cleared, and there will be blank vertical
            //   filling space...
            //   The rendering can be really different, and there's no real way
            //   of knowing which will be the best.
            //   So, for now, go with including them with inlines into the
            //   erm_final autoBoxing.
            // The above has become less critical after we added DO_NOT_CLEAR_OWN_FLOATS
            // and ALLOW_EXACT_FLOATS_FOOTPRINTS, and both options should render
            // similarly.
            // But still going with including them with inlines is best, as we
            // don't need to include them in the footprint (so, the limit of
            // 5 outer block float IDs is still available for real outer floats).
            if ( getParentNode()->getNodeId()==el_autoBoxing ) {
                // already autoboxed
                setRendMethod( erm_final );
                // This looks wrong: no reason to force child of autoBoxing to be
                // erm_final: most often, the autoBoxing has been created to contain
                // only inlines and set itself to be erm_final. So, it would have been
                // caught by the 'else if ( !hasBlockItems && hasInline )' above and
                // set to erm_final. If not, styles have changed, and it may contain
                // a mess of styles: it might be better to proceed with the following
                // cleanup (and have autoBoxing re-autoboxed... or not at all when
                // a cache file is used, and we'll end up being erm_final anyway).
                // But let's keep it, in case it handles some edge cases.
            } else {
                bool skipAutoboxLoop = false;
                // Most mixed-content HTML nodes only have block children plus
                // formatting whitespace text nodes. Drop these ignorable text
                // runs in one compaction pass before the older autobox loop,
                // so we don't pay for thousands of middle-of-array removals.
                if ( removeStandaloneWhitespaceTextChildrenInMixedContent(handleFloating) ) {
                    detectChildTypes( this, hasBlockItems, hasInline, hasInternalTableItems, hasFloating, handleFloating );
                    if ( !hasInline ) {
                        // If only block-ish children remain after that cleanup,
                        // we can avoid the autobox pass entirely.
                        setRendMethod( erm_block );
                        skipAutoboxLoop = true;
                    }
                }
                // cleanup or autobox
                int i = skipAutoboxLoop ? -1 : getChildCount()-1;
                for ( ; i>=0; i-- ) {
                    ldomNode * node = getChildNode(i);

                    // DEBUG TEST
                    // if ( getParentNode()->getChildIndex( getDataIndex() )<0 ) {
                    //    CRLog::error("Invalid parent->child relation for nodes %d->%d",
                    //              getParentNode()->getDataIndex(), getDataIndex() );
                    // }

                    // We want to keep float:'ing nodes with inline nodes, so they stick with their
                    // siblings inline nodes in an autoBox: the erm_final autoBox will deal
                    // with rendering the floating node, and the inline text around it
                    if ( isInlineNode(node) || (handleFloating && isFloatingNode(node)) ) {
                        int j = i-1;
                        for ( ; j>=0; j-- ) {
                            node = getChildNode(j);
                            if ( !isInlineNode(node) && !(handleFloating && isFloatingNode(node)) )
                                break;
                        }
                        j++;
                        // j..i are inline
                        if ( j>0 || i<(int)getChildCount()-1 ) {
                            // Avoid crash: we can't add/move nodes when a cache file exists
                            if ( false && getDocument()->hasCacheFile() ) // (20200626: this is no longer an issue)
                                getDocument()->setBoxingWishedButPreventedByCache();
                            else
                                autoboxChildren( j, i, handleFloating );
                        }
                        i = j;
                    }
                    else if ( i>0 && node->getRendMethod() == erm_final ) {
                        // (We skip the following if the current node is not erm_final, as
                        // if it is erm_block, we would break the block layout by making
                        // it all inline in an erm_final autoBoxing.)
                        // This node is not inline, but might be preceeded by a css_d_run_in node:
                        // https://css-tricks.com/run-in/
                        // https://developer.mozilla.org/en-US/docs/Web/CSS/display
                        //   "If the adjacent sibling of the element defined as "display: run-in" box
                        //   is a block box, the run-in box becomes the first inline box of the block
                        //   box that follows it. "
                        // Hopefully only used for footnotes in fb2 where the footnote number
                        // is in a block element, and the footnote text in another.
                        // fb2.css sets the first block to be "display: run-in" as an
                        // attempt to render both on the same line:
                        //   <section id="n1">
                        //     <title style="display: run-in; font-weight: bold;">
                        //       <p>1</p>
                        //     </title>
                        //     <p>Text footnote</p>
                        //   </section>
                        //
                        // This node might be that second block: look if preceeding node
                        // is "run-in", and if it is, bring them both in an autoBoxing.
                        ldomNode * prev = getChildNode(i-1);
                        ldomNode * inBetweenTextNode = NULL;
                        if ( prev->isText() && i-1>0 ) { // some possible empty text in between
                            inBetweenTextNode = prev;
                            prev = getChildNode(i-2);
                        }
                        if ( prev->isElement() && prev->getStyle()->display == css_d_run_in ) {
                            bool do_autoboxing = true;
                            int run_in_idx = inBetweenTextNode ? i-2 : i-1;
                            int block_idx = i;
                            if ( inBetweenTextNode ) {
                                if ( inBetweenTextNode->isWhitespaceText() ) {
                                    removeChildren(i-1, i-1);
                                    block_idx = i-1;
                                }
                                else {
                                    do_autoboxing = false;
                                }
                            }
                            if ( do_autoboxing ) {
                                CRLog::debug("Autoboxing run-in items");
                                // Sadly, to avoid having an erm_final inside another erm_final,
                                // we need to reset the block node to be inline (but that second
                                // erm_final would have been handled as inline anyway, except
                                // for possibly updating the strut height/baseline).
                                node->recurseMatchingElements( resetRendMethodToInline, isNotBoxingInlineBoxNode );
                                // No need to autobox if there are only 2 children (the run-in and this box)
                                if ( getChildCount()!=2 ) { // autobox run-in
                                    if ( false && getDocument()->hasCacheFile() ) // (20200626: this is no longer an issue)
                                        getDocument()->setBoxingWishedButPreventedByCache();
                                    else
                                        autoboxChildren( run_in_idx, block_idx, handleFloating );
                                }
                            }
                            i = run_in_idx;
                        }
                    }
                }
                // check types after autobox
                detectChildTypes( this, hasBlockItems, hasInline, hasInternalTableItems, hasFloating, handleFloating );
                if ( hasInline ) {
                    // Should not happen when autoboxing has been done above - but
                    // if we couldn't, fallback to erm_final that will render all
                    // children as inline
                    setRendMethod( erm_final );
                } else {
                    // All inlines have been wrapped into block autoBoxing elements
                    // (themselves erm_final): we can be erm_block
                    setRendMethod( erm_block );
                }
            }
        }
    }

    if ( hasInternalTableItems && BLOCK_RENDERING(rend_flags, COMPLETE_INCOMPLETE_TABLES) && getRendMethod() == erm_block ) {
        // We have only block items, whether the original ones or the
        // autoBoxing nodes we created to wrap inlines, and all empty
        // inlines have been removed.
        // Some of these block items are css_d_table_cell, css_d_table_row...:
        // if this node (their parent) has not the expected css_d_table_row
        // or css_d_table display style, we are an unproper parent: we want
        // to add the missing parent(s) as wrapper(s) between this node and
        // these children.
        // (If we ended up not being erm_block, and we contain css_d_table_*
        // elements, everything is already messed up.)
        // Note: we first used the same <autoBoxing> element used to box
        // inlines as the table wrapper, which was fine, except in some edge
        // cases where some real autoBoxing were wrongly re-used as the tabular
        // wrapper (and we ended up having erm_final containing other erm_final
        // which were handled just like erm_inline with ugly side effects...)
        // So, best to introduce a decicated element: <tabularBox>.
        //
        // We follow rules from the sections "Generate missing parents" and
        // "Remove irrelevant boxes" in:
        //   https://www.w3.org/TR/CSS22/tables.html#anonymous-boxes
        //   https://www.w3.org/TR/css-tables-3/#fixup (clearer than previous one)
        // Note: we do that not in the order given by the specs... As we walk
        // nodes deep first, we are here first "generating missing parents".
        // When walking up, and meeting a real css_d_table element, or
        // below when adding a generated erm_table tabularBox, we call
        // initTableRendMethods(0), which will "generate missing child wrappers".
        // Not really sure both orderings are equivalent, but let's hope it's ok...

        // So, let's generate missing parents:

        // "An anonymous table-row box must be generated around each sequence
        // of consecutive table-cell boxes whose parent is not a table-row."
        if ( d != css_d_table_row ) { // We're not a table row
            // Look if we have css_d_table_cell that we must wrap in a proper erm_table_row
            int last_table_cell = -1;
            int first_table_cell = -1;
            int nb_irrelevant = 0;
            bool did_wrap = false;
            int len = getChildCount();
            for ( int i=len-1; i>=0; i-- ) {
                ldomNode * child = getChildNode(i);
                int cd = child->getStyle()->display;
                int cm = child->getRendMethod();
                int is_whitespace = false;
                if ( child->getNodeId() == el_autoBoxing && child->getChildCount() == 1 && child->getChildNode(0)->isText() ) {
                    if ( child->getChildNode(0)->isWhitespaceText() )
                        is_whitespace = true;
                }
                if ( cd == css_d_table_cell ) {
                    if ( last_table_cell < 0 ) {
                        last_table_cell = i;
                        // We've met a css_d_table_cell, see if it is followed by
                        // tabularBox siblings we might have passed by: they might
                        // have been added by initTableRendMethods as a missing
                        // children of a css_d_table_row: make them part of the row.
                        for (int j=i+1; j<getChildCount(); j++) {
                            if ( getChildNode(j)->getNodeId()==el_tabularBox )
                                last_table_cell = j;
                            else
                                break;
                        }
                    }
                    if ( i == 0 )
                        first_table_cell = 0;
                    nb_irrelevant = 0; // reset (include passed-by irrelevants in the wrap)
                }
                else if ( last_table_cell >= 0 && child->getNodeId()==el_tabularBox ) {
                    // We've seen a css_d_table_cell and we're seeing a tabularBox:
                    // it might have been added by initTableRendMethods as a missing
                    // children of a css_d_table_row: make it part of the row
                    if ( i == 0 )
                        first_table_cell = 0;
                    nb_irrelevant = 0; // reset (include passed-by irrelevants in the wrap)
                }
                else if ( cd == css_d_none || cm == erm_invisible || is_whitespace ) {
                    // Will be wrapped or left as is depending on what we see next
                    nb_irrelevant++;
                    if ( i == 0 && last_table_cell >= 0 ) { // first node:
                        first_table_cell = nb_irrelevant;   // left it out
                    }
                }
                else { // non cell, non irrelevant, must be left out with the irrelevants not included
                    if ( last_table_cell >= 0)
                        first_table_cell = i+1+nb_irrelevant; // exclude the irrelevants from the wrap
                }
                if ( first_table_cell >= 0 ) {
                    if ( i==0 && getNodeId()==el_tabularBox && !did_wrap ) {
                        // We didn't have to wrap: all children are table cells or irrelevants,
                        // and we're not css_d_table_row, but we are a tabularBox!
                        // We were most probably created here in a previous rendering,
                        // so just set us to be the anonymous table row.
                        #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                            printf("initNodeRendMethod: (reused)wrapping unproper table cells %d>%d\n",
                                        first_table_cell, last_table_cell);
                        #endif
                        setRendMethod( erm_table_row );
                    }
                    else if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                        // (We can only move/add nodes while we don't yet have a cache file)
                        getDocument()->setBoxingWishedButPreventedByCache();
                    }
                    else {
                        #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                            printf("initNodeRendMethod: wrapping unproper table cells %d>%d\n",
                                        first_table_cell, last_table_cell);
                        #endif
                        ldomNode * tbox = boxWrapChildren(first_table_cell, last_table_cell, el_tabularBox);
                        if ( tbox && !tbox->isNull() ) {
                            tbox->setAttributeValue(LXML_NS_NONE, attr_T, U"MissingParentRow");
                            tbox->initNodeStyle();
                            tbox->setRendMethod( erm_table_row );
                        }
                        did_wrap = true;
                    }
                    last_table_cell = -1;
                    first_table_cell = -1;
                    nb_irrelevant = 0;
                }
            }
        }

        // "An anonymous table or inline-table box must be generated around each
        // sequence of consecutive proper table child boxes which are misparented."
        // Not sure if we should skip that for some values of this node's
        // style->display among css_d_table*. Let's do as litterally as the specs.
        int last_misparented = -1;
        int first_misparented = -1;
        int nb_irrelevant = 0;
        bool did_wrap = false;
        int len = getChildCount();
        for ( int i=len-1; i>=0; i-- ) {
            ldomNode * child = getChildNode(i);
            int cd = child->getStyle()->display;
            int cm = child->getRendMethod();
            int is_whitespace = false;
            if ( child->getNodeId() == el_autoBoxing && child->getChildCount() == 1 && child->getChildNode(0)->isText() ) {
                if ( child->getChildNode(0)->isWhitespaceText() )
                    is_whitespace = true;
            }
            bool is_misparented = false;
            if ( (cd == css_d_table_row || cm == erm_table_row)
                            && d != css_d_table && d != css_d_table_row_group
                            && d != css_d_table_header_group && d != css_d_table_footer_group ) {
                // A table-row is misparented if its parent is neither a table-row-group
                // nor a table-root box (we include by checking cm==erm_table_row any
                // anonymous table row created just above).
                is_misparented = true;
            }
            else if ( cd == css_d_table_column && d != css_d_table && d != css_d_table_column_group ) {
                // A table-column box is misparented if its parent is neither
                // a table-column-group box nor a table-root box.
                is_misparented = true;
            }
            else if ( d != css_d_table && (cd == css_d_table_row_group || cd == css_d_table_header_group
                                            || cd == css_d_table_footer_group || cd == css_d_table_column_group
                                            || cd == css_d_table_caption ) ) {
                // A table-row-group, table-column-group, or table-caption box is misparented
                // if its parent is not a table-root box.
                is_misparented = true;
            }
            if ( is_misparented ) {
                if ( last_misparented < 0 ) {
                    last_misparented = i;
                    // As above for table cells: grab passed-by tabularBox siblings
                    // to include them in the wrap
                    for (int j=i+1; j<getChildCount(); j++) {
                        if ( getChildNode(j)->getNodeId()==el_tabularBox )
                            last_misparented = j;
                        else
                            break;
                    }
                }
                if (i == 0)
                    first_misparented = 0;
                nb_irrelevant = 0; // reset (include passed-by irrelevants in the wrap)
            }
            else if ( last_misparented >= 0 && child->getNodeId()==el_tabularBox ) {
                // As above for table cells: include tabularBox siblings in the wrap
                if (i == 0)
                    first_misparented = 0;
                nb_irrelevant = 0; // reset (include passed-by irrelevants in the wrap)
            }
            else if ( cd == css_d_none || cm == erm_invisible || is_whitespace ) {
                // Will be wrapped or left as is depending on what we see next
                nb_irrelevant++;
                if ( i == 0 && last_misparented >= 0 ) { // first node:
                    first_misparented = nb_irrelevant;   // left it out
                }
            }
            else { // non misparented, non irrelevant, must be left out with the irrelevants not included
                if ( last_misparented >= 0 )
                    first_misparented = i+1+nb_irrelevant; // exclude the irrelevants from the wrap
            }
            if ( first_misparented >= 0 ) {
                if ( i==0 && getNodeId()==el_tabularBox && !did_wrap ) {
                    // We didn't have to wrap: all children are table cells or irrelevants,
                    // and we're not css_d_table, but we are a tabularBox!
                    // We were most probably created here in a previous rendering,
                    // so just set us to be the anonymous table.
                    #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                        printf("initNodeRendMethod: (reused)wrapping unproper table children %d>%d\n",
                                    first_misparented, last_misparented);
                    #endif
                    setRendMethod( erm_table );
                    initTableRendMethods( this, 0 );
                }
                else if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                    // (We can only move/add nodes while we don't yet have a cache file)
                    getDocument()->setBoxingWishedButPreventedByCache();
                }
                else {
                    #ifdef DEBUG_INCOMPLETE_TABLE_COMPLETION
                        printf("initNodeRendMethod: wrapping unproper table children %d>%d\n",
                                    first_misparented, last_misparented);
                    #endif
                    ldomNode * tbox = boxWrapChildren(first_misparented, last_misparented, el_tabularBox);
                    if ( tbox && !tbox->isNull() ) {
                        tbox->setAttributeValue(LXML_NS_NONE, attr_T, U"MissingParentTable");
                        tbox->initNodeStyle();
                        tbox->setRendMethod( erm_table );
                        initTableRendMethods( tbox, 0 );
                        tbox->persist();
                    }
                    did_wrap = true;
                }
                last_misparented = -1;
                first_misparented = -1;
                nb_irrelevant = 0;
                // Note:
                //   https://www.w3.org/TR/css-tables-3/#fixup
                //   "An anonymous table or inline-table box must be generated
                //    around [...] If the box's parent is an inline, run-in, or
                //    ruby box (or any box that would perform inlinification of
                //    its children), then an inline-table box must be generated;
                //    otherwise it must be a table box."
                // We don't handle the "inline parent > inline-table" rule,
                // because of one of the first checks at top of this function:
                // if this node (the parent) is css_d_inline, we didn't have
                // any detectChildTypes() and autoBoxing happening, stayed erm_inline
                // and didn't enter this section to do the tabularBox wrapping.
                // Changing this (incorrect) rule for css_d_inline opens many
                // bigger issues, so let's not support this (rare) case here.
                // So:
                //   <div>Some text <span style="display: table-cell">table-cell</span> and more text.</div>
                // will properly have the cell tabularBoxes'ed, which will be
                // inserted between 2 autoBoxing (the text nodes), because their
                // container is css_d_block DIV.
                // While:
                //   <div><span>Some text <span style="display: table-cell">table-cell</span> and more text.</span></div>
                // as the container is a css_d_inline SPAN, nothing will happen
                // and everything will be reset to erm_inline. The parent DIV
                // will just see that it contains a single erm_inline SPAN,
                // and won't do any boxing.
            }
        }
    }

    if ( d == css_d_ruby && BLOCK_RENDERING(rend_flags, ENHANCED) ) {
        // Ruby input can be quite loose and have various tag strategies (mono/group,
        // interleaved/tabular, double sided). Moreover, the specs have evolved between
        // 2001 and 2020 (<rbc> tag no more mentioned in 2020; <rtc> being just another
        // semantic container for Mozilla, and can be preceded by a bunch of <rt> which
        // are pronunciation containers, that don't have to be in an <rtc>...)
        // Moreover, various samples on the following pages don't close tags, and expect
        // the HTML parser to do that. We do that only when parsing .html files, but
        // we don't when parsing .epub files as they are expected to be balanced XHTML.
        //
        // References:
        //  https://www.w3.org/International/articles/ruby/markup
        //  https://www.w3.org/TR/ruby-use-cases/ differences between XHTML, HTML5 & HTML Extensions
        //  https://www.w3.org/TR/ruby/ Ruby Annotation, 2001
        //  http://darobin.github.io/html-ruby/ HTML Ruby Markup Extensions, 2015
        //  https://html.spec.whatwg.org/multipage/text-level-semantics.html#the-ruby-element HTML Living standard
        //  https://drafts.csswg.org/css-ruby/ CSS Ruby Layout, 2020
        //  https://developer.mozilla.org/en-US/docs/Web/HTML/Element/rtc
        //  https://chenhuijing.com/blog/html-ruby/ All about the HTML <ruby> element (in 2016)
        //  https://github.com/w3c/html/issues/291 How to handle legacy Ruby content that may use <rbc>?
        //  https://w3c.github.io/i18n-tests/results/ruby-html Browsers support
        //
        // We can handle quite a few of these variations with the following strategy.
        //
        // We want a <ruby> (which will stay inline) to only contain inlineBox>rubyBox elements
        // that will be set up to be rendered just as an inline-table:
        //   <ruby, "display: ruby", erm_inline>
        //     <inlineBox, erm_inline>  [1 or more, 1 per ruby segment]
        //       <rubyBox, erm_table>   [1]
        //         <rbc or rubyBox, erm_table_row>  [1]
        //           <rb or rubyBox, erm_final> base text </rb or /rubyBox>  [1 or more]
        //         </rbc or /rubyBox>
        //         <rtc or rubyBox, erm_table_row>  [1 or more, usually 1 or 2]
        //           <rt or rubyBox, erm_final> annotation text </rt or /rubyBox>  [1 or more]
        //         </rtc or /rubyBox>
        //       </rubyBox>
        //     </inlineBox>
        //     [some possible empty space text nodes between ruby segments]
        //   </ruby>
        //
        // (The re-ordering of the table rows, putting the first "rtc" above the "rbc",
        // will be done in renderTable(), as it is just needed there in its own internal
        // table data structures. The DOM will stay in its original order: the "rbc"
        // staying before followup "rtc", which will give us the correct baseline to use
        // for the whole structure: the baseline of the "rbc".
        //
        // We need to build all this when we meet a simple:
        //   <ruby>text1<rt>annot1</rt>text2<rt>annot2</rt> </ruby>
        // The only element we'll nearly always find inside a <ruby> is <rt>,
        // (but we can find sometimes a single <rtc> with no <rt>).
        //
        // One thing we might not handle well is white-space, which, depending on where
        // it happens, should be dropped or not. We drop some by putting it between table
        // elements, we keep some by putting it between the inlineBoxes, but not really
        // according to the complex rules in https://drafts.csswg.org/css-ruby/#box-fixup
        //
        // Some other notes:
        // - We can style some ruby elements, including some of the rubyBox we add, with:
        //     rt, rubyBox[T=rt] { font-size: 50%; font-variant-east-asian: ruby; }
        //     rubyBox { border: 1px solid green; }
        // - Note that on initial loading (HTML parsing, and this boxing here happening,
        //   the real ruby sub-elements present in the HTML will already be there in the
        //   DOM and have their style set, possibly inherited from their parent (the <ruby>
        //   element) *before* this boxing is happening. If we add a rubyBox, and it
        //   becomes the parent of a rb or rt, these rb or rt won't inherite from the
        //   rubyBox (that we may style). They also won't get styled by CSS selectors
        //   like "rubyBox > rt".
        //   But on a next re-renderings, as the DOM is kept, all this will happen.
        //   So: avoid such rules, and avoid setting inherit'able properties to
        //   the rubyBox elements; otherwise we may get different look on initial
        //   loading and on subsequent re-renderings.
        // - With some ruby constructs, the behaviour and rendering might be different
        //   whether we're parsing a HTML file or an EPUB file:
        //   - the HTML parser is able to auto-close tags, which is needed with most
        //     of the samples in the above URLs (but may fail on nested ruby with
        //     unbalanced tags, as auto-closing in one ruby might kill the other).
        //   - the EPUB XHTML parser expects balanced tags, and may work with nested
        //     ruby, but will not process ruby with unbalanced tags.

        // To make things easier to follow below (with the amount of nested rubyBoxes...),
        // we name the variables used to hold each of them:
        //   ibox1 : the inlineBox wrapping the 1st level rubyBox that will be erm_table (inline-table)
        //   rbox1 : the 1st level rubyBox that will be erm_table
        //   rbox2 : the 2nd level rubyBox that will be erm_table_row, like existing <rbc> and <rtc>
        //   rbox3 : the 3rd level rubyBox that will be a table cell (erm_final or erm_block), like existing <rb> and <rt>

        // Check if we have already wrapped: we should contain only <inlineBox>'ed <rubyBox>es
        // Note that <ruby style="display: ruby"> is all that is required to trigger this. When
        // wanting to disable ruby support, it's enough to just set <ruby> to "display: inline":
        // a change in "display:" value will cause a nodeDisplayStyleHash mismatch, and propose
        // a full reload with DOM rebuild, which will forget all the rubyBox we added.
        int len = getChildCount();
        bool needs_wrapping = len > 0;
        for ( int i=0; i<len; i++ ) {
            ldomNode * child = getChildNode(i);
            if ( child->isElement() && child->getNodeId() == el_inlineBox
                    && child->getChildCount() > 0 && child->getChildNode(0)->getNodeId() == el_rubyBox ) {
                // If we find one <inlineBox><rubyBox>, we created that previously and we ensured
                // there are only rubyBoxes, empty text nodes, or some trailing inline nodes
                // not followed by a <rt>: no need for more checks and work.
                needs_wrapping = false;
                break;
            }
        }
        if ( needs_wrapping ) {
            // 1) Wrap everything up to (and including consecutive ones) <rt> <rtc> <rp>
            // into <inlineBox><rubyBox>, and continue doing it after that.
            int first_to_wrap = -1;
            int last_to_wrap = -1;
            for ( int i=0; i<=len; i++ ) {
                ldomNode * child;
                lInt16 elemId;
                bool eoc = i == len; // end of children
                if ( !eoc ) {
                    child = getChildNode(i);
                    if ( child->isElement() ) {
                        elemId = child->getNodeId();
                    }
                    else {
                        elemId = child->isWhitespaceText() ? -2 : -1;
                        // When meeting an empty space (elemId==-2), we'll delay wrapping
                        // decision to when we process the next node.
                        // We'll also not start a wrap with it.
                    }
                }
                // A non-empty text node (elemId==-1) would trigger a wrap of what's before. If it happens
                // to be the last child, keep it included in the last wrap to not have some dangling text
                // (some publishers include 〘 and 〙 around a <rt> so that, when ruby is not supported,
                // these are displayed inline and wrap the annotation; we'd rather have them not shown by
                // having them wrapped and swallowed/hidden among table-like elements).
                if ( last_to_wrap >= 0 && (eoc || (elemId != el_rt && elemId != el_rtc && elemId != el_rp &&
                                                   elemId != -2 && !(elemId==-1 && i==len-1)) ) ) {
                    if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                        // (We can only move/add nodes while we don't yet have a cache file)
                        getDocument()->setBoxingWishedButPreventedByCache();
                    }
                    else {
                        if ( first_to_wrap < 0 )
                            first_to_wrap = 0;
                        ldomNode * rbox1 = boxWrapChildren(first_to_wrap, last_to_wrap, el_rubyBox);
                        if ( rbox1 && !rbox1->isNull() ) {
                            // Set an attribute for the kind of container we made (Ruby Segment)
                            // so we can style it via CSS.
                            rbox1->setAttributeValue(LXML_NS_NONE, attr_T, U"rseg");
                            rbox1->initNodeStyle();
                            // Update loop index and end
                            int removed = last_to_wrap - first_to_wrap;
                            i = i - removed;
                            len = len - removed;
                            // And wrap this rubyBox in an inlineBox
                            ldomNode * ibox1 = insertChildElement( first_to_wrap, LXML_NS_NONE, el_inlineBox );
                            moveItemsTo( ibox1, first_to_wrap+1, first_to_wrap+1 );
                            ibox1->initNodeStyle();
                        }
                        first_to_wrap = -1;
                        last_to_wrap = -1;
                    }
                }
                if (eoc)
                    break;
                if ( elemId == -1 ) { // isText(), non empty
                    if ( first_to_wrap < 0 ) {
                        first_to_wrap = i;
                    }
                    if ( i == len-1) { // last child: include it in the wrap (see above)
                        last_to_wrap = i;
                    }
                }
                else if ( elemId == -2 ) { // isText(), empty
                    // Don't start a wrap on it
                }
                else {
                    if ( first_to_wrap < 0 ) {
                        first_to_wrap = i;
                    }
                    if ( elemId == el_rt || elemId == el_rtc || elemId == el_rp ) {
                        last_to_wrap = i;
                        // Don't wrap yet: there can be followup other RT/RTC
                    }
                }
            }
            // 2) Enter each rubyBox we have created (they will be inline-table),
            // and wrap its content as needed to make rows (of rubyBox, rbc and rtc)
            // and cells (of rubyBox, rb and rt).
            len = getChildCount();
            for ( int i=0; i<len; i++ ) {
                ldomNode * ibox1 = getChildNode(i);
                if ( !ibox1->isElement() || ibox1->getNodeId() != el_inlineBox )
                    continue;
                ldomNode * rbox1 = ibox1->getChildCount() > 0 ? ibox1->getChildNode(0) : NULL;
                if ( !rbox1 || !rbox1->isElement() || rbox1->getNodeId() != el_rubyBox )
                    continue;
                // (Each rbox1 will be set erm_table)
                int len1 = rbox1->getChildCount();
                int first_to_wrap = -1;
                bool ruby_base_wrap_done = false;
                bool ruby_base_present = false;
                for ( int i1=0; i1<=len1; i1++ ) {
                    ldomNode * child;
                    lInt16 elemId = 0; // (should always get updated, but avoid "used but uninitialized" warning)
                    bool eoc = i1 == len1; // end of children
                    if ( !eoc ) {
                        child = rbox1->getChildNode(i1);
                        if ( child->isElement() ) {
                            elemId = child->getNodeId();
                        }
                        else {
                            elemId = child->isWhitespaceText() ? -2 : -1;
                            // When meeting an empty space (elemId==-2), we'll delay wrapping
                            // decision to when we process the next node.
                            // We'll also not start a wrap with it.
                        }
                    }
                    if ( first_to_wrap >= 0 && (
                                    eoc
                                 || ( !ruby_base_wrap_done && (elemId == el_rtc || elemId == el_rt || elemId == el_rp) )
                                 || (  ruby_base_wrap_done && elemId == el_rtc )
                                ) ) {
                        if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                            // (We can only move/add nodes while we don't yet have a cache file)
                            getDocument()->setBoxingWishedButPreventedByCache();
                        }
                        else {
                            ldomNode * rbox2 = rbox1->boxWrapChildren(first_to_wrap, i1-1, el_rubyBox);
                            if ( rbox2 && !rbox2->isNull() ) {
                                // Set an attribute for the kind of container we made (<rbc> or <rtc>-like),
                                // so we can style it like real <rbc> and <rtc> via CSS.
                                rbox2->setAttributeValue(LXML_NS_NONE, attr_T, ruby_base_wrap_done ? U"rtc" : U"rbc");
                                rbox2->initNodeStyle();
                                // Update loop index and end
                                int removed = i1-1 - first_to_wrap;
                                i1 = i1 - removed;
                                len1 = len1 - removed;
                            }
                            first_to_wrap = -1;
                        }
                        if ( !eoc && !ruby_base_wrap_done ) {
                            ruby_base_present = true; // We did create it
                        }
                        if (eoc)
                            break;
                    }
                    if ( elemId == -1 ) { // isText(), non empty
                        if ( first_to_wrap < 0 ) {
                            first_to_wrap = i1;
                        }
                    }
                    else if ( elemId == -2 ) { // isText(), empty
                        // Don't start a wrap on it
                    }
                    else {
                        if ( elemId == el_rbc || elemId == el_rtc ) {
                            // These are fine containers at this level.
                            // (If el_rbc, we shouldn't have found anything before
                            // it; if we did, just ignore it.)
                            first_to_wrap = -1;
                            ruby_base_wrap_done = true;
                            if ( elemId == el_rbc )
                                ruby_base_present = true;
                        }
                        else if ( first_to_wrap < 0 ) {
                            first_to_wrap = i1;
                            if ( elemId == el_rt || elemId == el_rp ) {
                                ruby_base_wrap_done = true;
                            }
                        }
                    }
                }
                if ( !ruby_base_present ) {
                    // <ruby><rt>annotation</rt></ruby> : add rubyBox for empty base text
                    if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                        getDocument()->setBoxingWishedButPreventedByCache();
                    }
                    else {
                        ldomNode * rbox2 = rbox1->insertChildElement( 0, LXML_NS_NONE, el_rubyBox );
                        rbox2->setAttributeValue(LXML_NS_NONE, attr_T, U"rbc");
                        rbox2->initNodeStyle();
                    }
                }
                // rbox1 now contains only <rbc>, <rtc> or <rubyBox> (which will be set erm_table_row)
                // 3) for each, ensure its content is <rb>, <rt>, and if not, wrap it in
                // a <rubyBox> (these will be all like table cells, set erm_final)
                len1 = rbox1->getChildCount();
                bool ruby_base_seen = false;
                for ( int i1=0; i1<len1; i1++ ) {
                    ldomNode * rbox2 = rbox1->getChildNode(i1);
                    if ( !rbox2->isElement() )
                        continue;
                    lInt16 elemId = rbox2->getNodeId();
                    lInt16 expected_child_elem_id;
                    if ( elemId == el_rbc ) {
                        expected_child_elem_id = el_rb;
                    }
                    else if ( elemId == el_rtc ) {
                        expected_child_elem_id = el_rt;
                    }
                    else if ( elemId == el_rubyBox ) {
                        expected_child_elem_id = ruby_base_seen ? el_rt : el_rb;
                    }
                    else { // unexpected
                        continue;
                    }
                    ruby_base_seen = true; // We're passing by a container, the first one being the base
                    bool has_expected = false;
                    int len2 = rbox2->getChildCount();
                    for ( int i2=0; i2<len2; i2++ ) {
                        ldomNode * child = rbox2->getChildNode(i2);
                        lInt16 childElemId = child->isElement() ? child->getNodeId() : -1;
                        if ( childElemId == expected_child_elem_id ) {
                            // If a single expected is found, assume everything is fine
                            // (other badly wrapped elements will just be ignored and invisible)
                            has_expected = true;
                            break;
                        }
                    }
                    if ( !has_expected ) {
                        // Wrap everything into a rubyBox
                        if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                            getDocument()->setBoxingWishedButPreventedByCache();
                        }
                        else {
                            if ( len2 > 0 ) { // some children to wrap
                                ldomNode * rbox3 = rbox2->boxWrapChildren(0, len2-1, el_rubyBox);
                                if ( rbox3 && !rbox3->isNull() ) {
                                    rbox3->setAttributeValue(LXML_NS_NONE, attr_T, expected_child_elem_id == el_rb ? U"rb" : U"rt");
                                    if ( elemId == el_rtc ) {
                                        // Firefox makes a <rtc>text</rtc> (without any <rt>) span the whole involved base
                                        rbox3->setAttributeValue(LXML_NS_NONE, attr_rbspan, U"99"); // (our max supported)
                                    }
                                    rbox3->initNodeStyle();
                                }
                            }
                            else { // no child to wrap
                                // We need to insert an empty element to play the role of a <td> for
                                // the table rendering code to work correctly.
                                ldomNode * rbox3 = rbox2->insertChildElement( 0, LXML_NS_NONE, el_rubyBox );
                                rbox3->setAttributeValue(LXML_NS_NONE, attr_T, expected_child_elem_id == el_rb ? U"rb" : U"rt");
                                rbox3->initNodeStyle();
                                // We need to add some text for the cell to ensure its height.
                                // We add a ZERO WIDTH SPACE, which will not collapse into nothing
                                rbox3->insertChildText(U"\x200B");
                            }
                        }
                    }
                }
            }
        }
        // All wrapping done, or assumed to have already been done correctly.
        // We can set the rendering methods to make all this a table.
        // All unexpected elements will be erm_invisible
        len = getChildCount();
        for ( int i=0; i<len; i++ ) {
            ldomNode * ibox1 = getChildNode(i);
            if ( !ibox1->isElement() || ibox1->getNodeId() != el_inlineBox )
                continue;
            ibox1->setRendMethod( erm_inline );
            ldomNode * rbox1 = ibox1->getChildCount() > 0 ? ibox1->getChildNode(0) : NULL;
            if ( rbox1 && rbox1->isElement() && rbox1->getNodeId() == el_rubyBox ) {
                // First level rubyBox: each will be an inline table
                rbox1->setRendMethod( erm_table );
                int len1 = rbox1->getChildCount();
                for ( int i1=0; i1<len1; i1++ ) {
                    ldomNode * rbox2 = rbox1->getChildNode(i1);
                    if ( rbox2->isElement() ) {
                        rbox2->setRendMethod( erm_invisible );
                        lInt16 rb2elemId = rbox2->getNodeId();
                        if ( rb2elemId == el_rubyBox || rb2elemId == el_rbc || rb2elemId == el_rtc ) {
                            // Second level rubyBox: each will be a table row
                            rbox2->setRendMethod( erm_table_row );
                            int len2 = rbox2->getChildCount();
                            for ( int i2=0; i2<len2; i2++ ) {
                                ldomNode * rbox3 = rbox2->getChildNode(i2);
                                if ( rbox3->isElement() ) {
                                    rbox3->setRendMethod( erm_invisible );
                                    lInt16 rb3elemId = rbox3->getNodeId();
                                    if ( rb3elemId == el_rubyBox || rb3elemId == el_rb || rb3elemId == el_rt ) {
                                        // Third level rubyBox: each will be a table cell.
                                        // (As all it content has previously been reset to erm_inline)
                                        //  /\ This is no more true, but we expect to find inline
                                        //  content, with possibly some nested ruby.
                                        // We can have the cell erm_final.
                                        rbox3->setRendMethod( erm_final );
                                    }
                                    // We let <rp> be invisible like other unexpected elements
                                }
                                rbox3->persist();
                            }
                        }
                        rbox2->persist();
                    }
                    rbox1->persist();
                }
            }
        }
    }

    bool handled_as_float = false;
    if (BLOCK_RENDERING(rend_flags, WRAP_FLOATS)) {
        // While loading the document, we want to put any element with float:left/right
        // inside an internal floatBox element with no margin in its style: this
        // floatBox's RenderRectAccessor will have the position and width/height
        // of the outer element (with margins inside), while the RenderRectAccessor
        // of the wrapped original element itself will have the w/h of the element,
        // including borders but excluding margins (as it is done for all elements
        // by crengine).
        // That makes out the following rules:
        // - a floatBox has a single child: the original floating element.
        // - a non-floatBox element with style->float_ must be wrapped in a floatBox
        //   which will get the same style->float_ (happens in the initial document
        //   loading)
        // - if it already has a floatBox parent, no need to do it again, just ensure
        //   the style->float_ are the same (happens when re-rendering)
        // - if the element has lost its style->float_ (style tweak applied), or
        //   WRAP_FLOATS disabled, as we can't remove the floatBox (we can't
        //   modify the DOM once a cache has been made): update the floatBox's
        //   style->float_ and style->display and rendering method to be the same
        //   as the element: this will limit the display degradation when such
        //   change happen (but a full re-loading will still be suggested to the
        //   user, and should probably be accepted).
        // So, to allow toggling FLOAT_FLOATBOXES with less chance of getting
        // a _nodeDisplayStyleHash change (and so, a need for document reloading),
        // it's best to use WRAP_FLOATS even when flat rendering is requested.
        //
        // Note that, when called in the XML loading phase, we can't update
        // a node style (with getStyle(), copystyle(), setStyle()) as, for some reason
        // not pinpointed, it could affect and mess with the upcoming node parsing.
        // We can just set the style of an element we add (and only once, setting it
        // twice would cause the same mess). But in the re-rendering phase, we can
        // update a node style as much as we want.
        bool isFloating = getStyle()->float_ > css_f_none;
        bool isFloatBox = (getNodeId() == el_floatBox);
        if ( isFloating || isFloatBox ) {
            handled_as_float = true;
            ldomNode * parent = getParentNode();
            bool isFloatBoxChild = (parent && (parent->getNodeId() == el_floatBox));
            if ( isFloatBox ) {
                // Wrapping floatBox already made
                if (getChildCount() != 1) {
                    CRLog::error("floatBox with zero or more than one child");
                    crFatalError();
                }
                // Update floatBox style according to child's one
                ldomNode * child = getChildNode(0);
                css_style_ref_t child_style = child->getStyle();
                css_style_ref_t my_style = getStyle();
                css_style_ref_t my_new_style( new css_style_rec_t );
                copystyle(my_style, my_new_style);
                my_new_style->float_ = child_style->float_;
                if (child_style->display <= css_d_inline) { // when !PREPARE_FLOATBOXES
                    my_new_style->display = css_d_inline; // become an inline wrapper
                }
                else if (child_style->display == css_d_none) {
                    my_new_style->display = css_d_none; // stay invisible
                }
                else { // everything else (including tables) must be wrapped by a block
                    my_new_style->display = css_d_block;
                }
                setStyle(my_new_style);
                // When re-rendering, setNodeStyle() has already been called to set
                // our style and font, so no need for calling initNodeFont() here,
                // as we didn't change anything related to font in the style (and
                // calling it can cause a style hash mismatch for some reason).

                // Update floatBox rendering method according to child's one
                // It should be erm_block by default (the child can be erm_final
                // if it contains text), except if the child has stayed inline
                // when !PREPARE_FLOATBOXES
                if (child->getRendMethod() == erm_inline)
                    setRendMethod( erm_inline );
                else if (child->getRendMethod() == erm_invisible)
                    setRendMethod( erm_invisible );
                else
                    setRendMethod( erm_block );
            }
            else if ( isFloatBoxChild ) {
                // Already floatBox'ed, nothing special to do
            }
            else if ( parent ) { // !isFloatBox && !isFloatBoxChild
                // Element with float:, that has not been yet wrapped in a floatBox.
                // Like above, don't do any node moving when there is already a
                // cache file, to avoid some unclear segfaults.
                // (If new floats appear after loading, we won't render well, but
                // a style hash mismatch will happen and the user will be
                // suggested to reload the book with cache cleaned.)
                if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                    getDocument()->setBoxingWishedButPreventedByCache();
                }
                else {
                    // Replace this element with a floatBox in its parent children collection,
                    // and move it inside, as the single child of this floatBox.
                    int pos = getNodeIndex();
                    ldomNode * fbox = parent->insertChildElement( pos, LXML_NS_NONE, el_floatBox );
                    parent->moveItemsTo( fbox, pos+1, pos+1 ); // move this element from parent into fbox

                    // If we have float:, this just-created floatBox should be erm_block,
                    // unless the child has been kept inline
                    if ( !BLOCK_RENDERING(rend_flags, PREPARE_FLOATBOXES) && getRendMethod() == erm_inline)
                        fbox->setRendMethod( erm_inline );
                    else
                        fbox->setRendMethod( erm_block );

                    // We want this floatBox to have no real style (and it surely
                    // should not have the margins of the child), but it should probably
                    // have the inherited properties of the node parent, just like the child
                    // had them. We can't just copy the parent style into this floatBox, as
                    // we don't want its non-inherited properties like background-color which
                    // could be drawn over some other content if this float has some negative
                    // margins.
                    // So, we can't really do this:
                    //    // Move float and display from me into my new fbox parent
                    //    css_style_ref_t mystyle = getStyle();
                    //    css_style_ref_t parentstyle = parent->getStyle();
                    //    css_style_ref_t fboxstyle( new css_style_rec_t );
                    //    copystyle(parentstyle, fboxstyle);
                    //    fboxstyle->float_ = mystyle->float_;
                    //    fboxstyle->display = mystyle->display;
                    //    fbox->setStyle(fboxstyle);
                    //    fbox->initNodeFont();
                    //
                    // Best to use lvrend.cpp setNodeStyle(), which will properly set
                    // this new node style with inherited properties from its parent,
                    // and we made it do this specific propagation of float_ and
                    // display from its single children, only when it has styles
                    // defined (so, only on initial loading and not on re-renderings).
                    setNodeStyle( fbox, parent->getStyle(), parent->getFont() );

                    // We would have liked to reset style->float_ to none in the
                    // node we moved in the floatBox, for correctness sake.
                    //    css_style_ref_t mynewstyle( new css_style_rec_t );
                    //    copystyle(mystyle, mynewstyle);
                    //    mynewstyle->float_ = css_f_none;
                    //    mynewstyle->display = css_d_block;
                    //    setStyle(mynewstyle);
                    //    initNodeFont();
                    // Unfortunatly, we can't yet re-set a style while the DOM
                    // is still being built (as we may be called during the loading
                    // phase) without many font glitches.
                    // So, we'll have a floatBox with float: that contains a span
                    // or div with float: - the rendering code may have to check
                    // for that: ->isFloatingBox() was added for that.
                }
            }
        }
    }

    // (If a node is both inline-block and float: left/right, float wins.)
    if (BLOCK_RENDERING(rend_flags, BOX_INLINE_BLOCKS) && !handled_as_float) {
        // (Similar to what we do above for floats, but simpler.)
        // While loading the document, we want to put any element with
        // display: inline-block or inline-table inside an internal inlineBox
        // element with no margin in its style: this inlineBox's RenderRectAccessor
        // will have the width/height of the outer element (with margins inside),
        // while the RenderRectAccessor of the wrapped original element itself
        // will have the w/h of the element, including borders but excluding
        // margins (as it is done for all elements by crengine).
        // That makes out the following rules:
        // - a inlineBox has a single child: the original inline-block element.
        // - an element with style->display: inline-block/inline-table must be
        //   wrapped in a inlineBox, which will get the same style->vertical_align
        //   (happens in the initial document loading)
        // - if it already has a inlineBox parent, no need to do it again, just ensure
        //   the style->vertical_align are the same (happens when re-rendering)
        // - if the element has lost its style->display: inline-block (style tweak
        //   applied), or BOX_INLINE_BLOCKS disabled, as we can't remove the
        //   inlineBox (we can't modify the DOM once a cache has been made):
        //   the inlineBox and its children will both be set to erm_inline
        //   (but as ->display has changed, a full re-loading will be suggested
        //   to the user, and should probably be accepted).
        // - a inlineBox has ALWAYS ->display=css_d_inline and erm_method=erm_inline
        // - a inlineBox child keeps its original ->display, and may have
        //   erm_method = erm_final or erm_block (depending on its content)
        bool isInlineBlock = (d == css_d_inline_block || d == css_d_inline_table);
        bool isInlineBox = (getNodeId() == el_inlineBox);
        if ( isInlineBlock || isInlineBox ) {
            ldomNode * parent = getParentNode();
            bool isInlineBoxChild = (parent && (parent->getNodeId() == el_inlineBox));
            if ( isInlineBox ) {
                // Wrapping inlineBox already made
                if (getChildCount() != 1) {
                    CRLog::error("inlineBox with zero or more than one child");
                    crFatalError();
                }
                // Update inlineBox style according to child's one
                ldomNode * child = getChildNode(0);
                css_style_ref_t child_style = child->getStyle();
                css_style_ref_t my_style = getStyle();
                css_style_ref_t my_new_style( new css_style_rec_t );
                copystyle(my_style, my_new_style);
                if (child_style->display == css_d_inline_block || child_style->display == css_d_inline_table) {
                    my_new_style->display = css_d_inline; // become an inline wrapper
                    // We need it to have the vertical_align from the child
                    // (it's the only style we need for proper inline layout).
                    my_new_style->vertical_align = child_style->vertical_align;
                    setRendMethod( erm_inline );
                }
                else if ( isEmbeddedBlockBoxingInlineBox(true) ) {
                    my_new_style->display = css_d_inline; // wrap bogus "block among inlines" in inline
                    setRendMethod( erm_inline );
                }
                else if (child_style->display <= css_d_inline) {
                    my_new_style->display = css_d_inline; // wrap inline in inline
                    setRendMethod( erm_inline );
                }
                else if (child_style->display == css_d_none) {
                    my_new_style->display = css_d_none; // stay invisible
                    setRendMethod( erm_invisible );
                }
                else { // everything else must be wrapped by a block
                    my_new_style->display = css_d_block;
                    setRendMethod( erm_block );
                }
                setStyle(my_new_style);
                // When re-rendering, setNodeStyle() has already been called to set
                // our style and font, so no need for calling initNodeFont() here,
                // as we didn't change anything related to font in the style (and
                // calling it can cause a style hash mismatch for some reason).
            }
            else if ( isInlineBoxChild ) {
                // Already inlineBox'ed, nothing special to do
            }
            else if ( parent ) { // !isInlineBox && !isInlineBoxChild
                // Element with display: inline-block/inline-table, that has not yet
                // been wrapped in a inlineBox.
                // Like above, don't do any node moving when there is already a
                // cache file, to avoid some unclear segfaults.
                // (If new inline-block appear after loading, we won't render well,
                // but a style hash mismatch will happen and the user will be
                // suggested to reload the book with cache cleaned.)
                if ( false && getDocument()->hasCacheFile() ) { // (20200626: this is no longer an issue)
                    getDocument()->setBoxingWishedButPreventedByCache();
                }
                else {
                    // Replace this element with a inlineBox in its parent children collection,
                    // and move it inside, as the single child of this inlineBox.
                    int pos = getNodeIndex();
                    ldomNode * ibox = parent->insertChildElement( pos, LXML_NS_NONE, el_inlineBox );
                    parent->moveItemsTo( ibox, pos+1, pos+1 ); // move this element from parent into ibox
                    ibox->setRendMethod( erm_inline );

                    // We want this inlineBox to have no real style (and it surely
                    // should not have the margins of the child), but it should probably
                    // have the inherited properties of the node parent, just like the child
                    // had them. We can't just copy the parent style into this inlineBox, as
                    // we don't want its non-inherited properties like background-color which
                    // could be drawn over some other content if this float has some negative
                    // margins.
                    // Best to use lvrend.cpp setNodeStyle(), which will properly set
                    // this new node style with inherited properties from its parent,
                    // and we made it do this specific propagation of vertical_align
                    // from its single child, only when it has styles defined (so,
                    // only on initial loading and not on re-renderings).
                    setNodeStyle( ibox, parent->getStyle(), parent->getFont() );
                }
            }
        }
    }

    #if MATHML_SUPPORT==1
        if ( getNodeId()==el_math && getDocument()->isBeingParsed() ) {
            // Skip that uneeded work if the <math> element is "display:none"
            if ( getRendMethod() != erm_invisible ) {
                fixupMathMLMathElement( this );
            }
        }
    #endif

    // If this node is erm_final and has ::first-line CSS rules, create the
    // pseudoElem[FirstLine] and clone the children now that all boxing is done.
    // Children have their final rendMethods, so clones will reflect the correct
    // post-boxing DOM structure.
    if ( getRendMethod() == erm_final && hasAttribute(attr_HasFirstLine) ) {
        ensureFirstLine();
    }

    persist();
}
#endif

void ldomElementWriter::onBodyExit()
{
    if ( _isSection ) {
        // Generic handling of FictionBook (FB2) structure (nested <section><title>),
        // from which we build a TOC at DOM built time. This works also with
        // other formats that get a <FictionBook> based DOM, but it shouldn't
        // trigger much with other HTML based formats like HTML and EPUB, that
        // will get their TOC from some other context/source.
        updateTocItem();
    }

#if BUILD_LITE!=1
    if ( !_document->isDefStyleSet() )
        return;
    if ( !_bodyEnterCalled ) {
        onBodyEnter();
    }
    if ( _pseudoElementAfterChildIndex >= 0 ) {
        if ( _pseudoElementAfterChildIndex != _element->getChildCount()-1 ) {
            // Not the last child: move it there
            // (moveItemsTo() works just fine when the source node is also the
            // target node: remove it, and re-add it, so, adding it at the end)
            _element->moveItemsTo( _element, _pseudoElementAfterChildIndex, _pseudoElementAfterChildIndex);
        }
        // Now that all the real children of this node have had their
        // style set, we can init the style of the "After" pseudo
        // element, and its rend method as it has no children.
        ldomNode * child = _element->getChildNode(_element->getChildCount()-1);
        child->initNodeStyle();
        child->initNodeRendMethod();
    }

    // If this element has the HasFirstLetter attribute flag, now that it has gotten
    // all its children, we can find the child text node that provides the first letter
    // and create a pseudoElem FirstLetter as the previous sibling of that text node
    if ( _element->hasAttribute(attr_HasFirstLetter) ) {
        _element->ensureFirstLetter(true); // true = init style during DOM building
    }

    // pseudoElem[FirstLine] creation is deferred to initNodeRendMethod()
    // which runs after all boxing is complete (inlineBox, autoBox, etc.).

//    if ( _element->getStyle().isNull() ) {
//        lString32 path;
//        ldomNode * p = _element->getParentNode();
//        while (p) {
//            path = p->getNodeName() + U"/" + path;
//            p = p->getParentNode();
//        }
//        //CRLog::error("style not initialized for element 0x%04x %s path %s", _element->getDataIndex(), LCSTR(_element->getNodeName()), LCSTR(path));
//        crFatalError();
//    }
    _element->initNodeRendMethod();

    if ( _stylesheetIsSet )
        _document->getStyleSheet()->pop();
#endif
}

void ldomElementWriter::onText( const lChar32 * text, int len, lUInt32, bool insert_before_last_child )
{
    //logfile << "{t";
    {
        // normal mode: store text copy
        if ( _isBlock && _element->getChildCount()==0 && IsEmptySpace( text, len ) && !(_flags&TXTFLG_PRE) ) {
            // but not if first empty space string of a non-pre block node
            //CRLog::trace("ldomElementWriter::onText: Ignoring first empty space of block item");
            return;
        }
        if ( _stripLeadingNewlineChar ) {
            // "In the HTML syntax, a leading newline character immediately
            // following the pre element start tag is stripped."
            if ( len > 0 && *text == '\n' && _element->getChildCount()==0 ) {
                text++;
                len--;
            }
            _stripLeadingNewlineChar = false; // we won't need to care further
        }
        lString8 s8 = UnicodeToUtf8(text, len);
        _element->insertChildText(s8, insert_before_last_child);
    }
    //logfile << "}";
}


//#define DISABLE_STYLESHEET_REL
#if BUILD_LITE!=1
/// if stylesheet file name is set, and file is found, set stylesheet to its value
bool ldomNode::applyNodeStylesheet()
{
#ifndef DISABLE_STYLESHEET_REL
    CRLog::trace("ldomNode::applyNodeStylesheet()");
    if ( !getDocument()->getDocFlag(DOC_FLAG_ENABLE_INTERNAL_STYLES) ) // internal styles are disabled
        return false;

    if ( getNodeId() != el_DocFragment && getNodeId() != el_body )
        return false;
    if ( getNodeId() == el_DocFragment && getDocument()->getContainer().isNull() )
        return false;

    // Here, we apply internal stylesheets that have been saved as attribute or
    // child element by the HTML parser for EPUB or plain HTML documents.

    // For epub documents, for each included .html in the epub, the first css
    // file link may have been put as the value of an added attribute to
    // the <DocFragment> element:
    //     <DocFragment StyleSheet="path to css file">
    //
    // For epub and html documents, the content of one or more <head><style>
    // elements, as well as all (only the 2nd++ for epub) linked css files,
    // with @import url(), have been put into an added child element:
    //     <DocFragment><stylesheet>css content</stylesheet><body>...</body></DocFragment>
    //     <body><stylesheet>css content</stylesheet>...</body>

    bool stylesheetChanged = false;

    // Remember this DocFragment's index for the duration of CSS
    // parsing, so registerFontFace() can scope @font-face rules to this DocFragment.
    if ( getNodeId() == el_DocFragment )
        getDocument()->setParsingDocFragmentIdx((int)getNodeIndex());

    if ( getNodeId() == el_DocFragment && hasAttribute(attr_StyleSheet) ) {
        getDocument()->_stylesheet.push();
        stylesheetChanged = getDocument()->parseStyleSheet(getAttributeValue(attr_StyleSheet));
        if ( !stylesheetChanged )
            getDocument()->_stylesheet.pop();
    }
    if ( getChildCount() > 0 ) {
        ldomNode *styleNode = getChildNode(0);

        if ( styleNode && styleNode->getNodeId()==el_stylesheet ) {
            if ( false == stylesheetChanged) {
                getDocument()->_stylesheet.push();
            }
            if ( getDocument()->parseStyleSheet(styleNode->getAttributeValue(attr_href),
                                                styleNode->getText()) ) {
                stylesheetChanged = true;
            } else if (false == stylesheetChanged) {
                getDocument()->_stylesheet.pop();
            }
        }
    }

    if ( getNodeId() == el_DocFragment )
        getDocument()->setParsingDocFragmentIdx(-1);

    return stylesheetChanged;
#endif
    return false;
}

void ldomNode::gatherStylesheetMatchingRulesets(const lString8 & css, bool include_document_stylesheets, lString8Collection & matches) {
    LVStyleSheet styleSheet(getDocument());
    styleSheet.gatherNodeMatchingRulesets(this, css.c_str(), true, matches); // useragent sheet
    if ( include_document_stylesheets ) {
        // Find the nodes and stylesheets as in ldomNode::applyNodeStylesheet() above.
        // (This also handles FB2's <FictionBook><stylesheet> as in ldomDocument::applyDocumentStyleSheet().)
        for ( ldomNode * tmp = this; tmp && !tmp->isNull() && !tmp->isRoot(); tmp = tmp->getParentNode() ) {
            lUInt16 nodeId = tmp->getNodeId();
            if ( nodeId == el_DocFragment && tmp->hasAttribute(attr_StyleSheet) ) {
                LVImportStylesheetParser parser(getDocument());
                parser.gatherNodeMatchingRulesets(tmp->getAttributeValue(attr_StyleSheet), this, matches);
            }
            if ( nodeId == el_DocFragment || nodeId == el_body || nodeId == el_FictionBook) {
                if ( tmp->getChildCount() > 0 ) {
                    ldomNode *styleNode = tmp->getChildNode(0);
                    if ( styleNode && styleNode->getNodeId()==el_stylesheet ) {
                        LVImportStylesheetParser parser(getDocument());
                        parser.gatherNodeMatchingRulesets(styleNode->getAttributeValue(attr_href), styleNode->getText(), cs8("head styles"), this, matches);
                    }
                }
            }
        }
    }
}

#endif

void ldomElementWriter::addAttribute( lUInt16 nsid, lUInt16 id, const lChar32 * value )
{
    getElement()->setAttributeValue(nsid, id, value);
#if BUILD_LITE!=1
    /* This is now done by ldomDocumentFragmentWriter::OnTagOpen() directly,
     * as we need to do it too for <DocFragment><stylesheet> tag, and not
     * only for <DocFragment StyleSheet="path_to_css_1st_file"> attribute.
    if ( id==attr_StyleSheet ) {
        _stylesheetIsSet = _element->applyNodeStylesheet();
    }
    */
#endif
}

ldomElementWriter * ldomDocumentWriter::pop( ldomElementWriter * obj, lUInt16 id )
{
    // First check if there's an element with provided id in the stack
    //logfile << "{p";
    ldomElementWriter * tmp = obj;
    for ( ; tmp; tmp = tmp->_parent )
    {
        //logfile << "-";
        if (tmp->getElement()->getNodeId() == id)
            break;
    }
    //logfile << "1";
    if (!tmp)
    {
        // No element in the stack with provided id: nothing to close, stay at current element
        //logfile << "-err}";
        return obj; // error!!!
    }
    ldomElementWriter * tmp2 = NULL;
    //logfile << "2";
    for ( tmp = obj; tmp; tmp = tmp2 )
    {
        //logfile << "-";
        tmp2 = tmp->_parent;
        bool stop = (tmp->getElement()->getNodeId() == id);
        ElementCloseHandler( tmp->getElement() );
        delete tmp;
        if ( stop )
            return tmp2;
    }
    /*
    logfile << "3 * ";
    logfile << (int)tmp << " - " << (int)tmp2 << " | cnt=";
    logfile << (int)tmp->getElement()->childCount << " - "
            << (int)tmp2->getElement()->childCount;
    */
    //logfile << "}";
    return tmp2;
}

ldomElementWriter::~ldomElementWriter()
{
    //CRLog::trace("~ldomElementWriter for element 0x%04x %s", _element->getDataIndex(), LCSTR(_element->getNodeName()));
    //getElement()->persist();
    onBodyExit();
}




/////////////////////////////////////////////////////////////////
/// ldomDocumentWriter
// Used to parse expected XHTML (possibly made by crengine or helpers) for
// formats: FB2, RTF, WORD, plain text, PDB(txt)
// Also used for EPUB to build a single document, but driven by ldomDocumentFragmentWriter
// for each individual HTML files in the EPUB.
// For all these document formats, it is fed by HTMLParser that does
// convert to lowercase the tag names and attributes.
// ldomDocumentWriter expects balanced XHTML, and does NOT handle HTML unbalanced
// tags as allowed by the HTML specs (auto-closing of no-content element like <hr>,
// implicit closing of some previous elements when meeting new elements like <p>...
// that ldomDocumentWriterFilter does handle), but may auto-close any unclosed
// element when meeting a close tag for a parent.
// This means it will not fail when fed unbalanced HTML, but it may generate
// a DOM different from the HTML expected one.

// overrides
void ldomDocumentWriter::OnStart(LVFileFormatParser * parser)
{
    //logfile << "ldomDocumentWriter::OnStart()\n";
    // add document root node
    //CRLog::trace("ldomDocumentWriter::OnStart()");
    if ( !_headerOnly )
        _stopTagId = 0xFFFE;
    else {
        _stopTagId = el_description;
        //CRLog::trace( "ldomDocumentWriter() : header only, tag id=%d", _stopTagId );
    }
    LVXMLParserCallback::OnStart( parser );
    _currNode = new ldomElementWriter(_document, 0, 0, NULL);
}

void ldomDocumentWriter::OnStop()
{
    //logfile << "ldomDocumentWriter::OnStop()\n";
    while (_currNode)
        _currNode = pop( _currNode, _currNode->getElement()->getNodeId() );
}

/// called after > of opening tag (when entering tag body)
// Note to avoid confusion: all tags HAVE a body (their content), so this
// is called on all tags.
// But in this, we do some specifics for tags that ARE a <BODY> tag.
void ldomDocumentWriter::OnTagBody()
{
    if ( !_currNode )
        return;

    // Specific if we meet the <BODY> tag and we have styles to apply and
    // store in the DOM
    // (This can't happen with EPUBs: the ldomDocumentFragmentWriter that
    // drives this ldomDocumentWriter has parsed the HEAD STYLEs and LINKs
    // of each individual HTML file, and we see from them only their BODY:
    // _headStyleText and _stylesheetLinks are then empty. Styles for EPUB
    // are handled in :OnTagOpen() when being a DocFragment and meeting
    // the BODY.)
    if ( _currNode->getElement() && _currNode->getElement()->getNodeId() == el_body &&
            ( !_headStyleText.empty() || _stylesheetLinks.length() > 0 ) ) {
        // If we're BODY, and we have meet styles in the previous HEAD
        // (links to css files or <STYLE> content), we need to save them
        // in an added <body><stylesheet> element so they are in the DOM
        // and saved in the cache, and found again when loading from cache
        // and applied again when a re-rendering is needed.

        // Make out an aggregated single stylesheet text.
        // @import's need to be first in the final stylesheet text
        lString32 imports;
        for (int i = 0; i < _stylesheetLinks.length(); i++) {
            lString32 import("@import url(\"");
            import << _stylesheetLinks.at(i);
            import << "\")";
            if ( !_stylesheetLinksMediaConditions.at(i).empty() ) {
                import << " ";
                import << _stylesheetLinksMediaConditions.at(i);
            }
            import << ";\n";
            imports << import;
        }
        lString32 styleText = imports + _headStyleText;
        _stylesheetLinks.clear();
        _stylesheetLinksMediaConditions.clear();
        _headStyleText.clear();

        // It's only at this point that we push() the previous stylesheet state
        // and apply the combined style text we made to the document:
        if ( _document->getDocFlag(DOC_FLAG_ENABLE_INTERNAL_STYLES) ) {
            _document->getStyleSheet()->push();
            _popStyleOnFinish = true; // superclass ~ldomDocumentWriter() will do the ->pop()
            _document->parseStyleSheet(lString32(), styleText);
            // printf("applied: %s\n", LCSTR(styleText));
            // apply any FB2 stylesheet too, so it's removed too when pop()
            _document->applyDocumentStyleSheet();
        }
        // We needed to add that /\ to the _document->_stylesheet before this
        // onBodyEnter \/, for any body {} css declaration to be available
        // as this onBodyEnter will apply the current _stylesheet to this BODY node.
        // But before that, also re-init the style of the parent <HTML>, which may
        // get styled by the stylesheets, and this <BODY> may inherit styles from it.
        ldomNode * parentNode = _currNode->_element->getParentNode();
        if ( parentNode->getNodeId() == el_html ) {
            parentNode->initNodeStyle();
        }
        // Now, enter the body (which will get its styled applied)
        _currNode->onBodyEnter();
        _flags = _currNode->getFlags(); // _flags may have been updated (if white-space: pre)
        // And only after this we can add the <stylesheet> as a first child
        // element of this BODY node. It will not be displayed thanks to fb2def.h:
        //   XS_TAG1D( stylesheet, true, css_d_none, css_ws_inherit )
        OnTagOpen(U"", U"stylesheet");
        OnTagBody();
        OnText(styleText.c_str(), styleText.length(), 0);
        OnTagClose(U"", U"stylesheet");
        CRLog::trace("added BODY>stylesheet child element with HEAD>STYLE&LINKS content");
    }
    else { // for all other tags (including BODY when no style)
        #if MATHML_SUPPORT==1
            if ( _currNode->_insideMathML ) {
                // All attributes are set, this may add other attributes depending
                // on ancestors: to be done before onBodyEnter() if these attributes
                // may affect styling.
                _mathMLHelper.handleMathMLtag(this, MATHML_STEP_NODE_SET, el_NULL);
            }
        #endif
        _currNode->onBodyEnter();
        _flags = _currNode->getFlags(); // _flags may have been updated (if white-space: pre)
    }

    #if MATHML_SUPPORT==1
        if ( _currNode->_insideMathML ) {
            // At this point, the style for this node has been applied.
            // Check if the <math> element (or any of its parent) is display:none,
            // in which case we don't need to spend time handling MathML that
            // won't be shown.
            if ( _currNode->getElement()->getNodeId()==el_math && hasInvisibleParent(_currNode->getElement()) ) {
                _currNode->_insideMathML = false;
            }
            else {
                // This may create a wrapping mathBox around all this element's children
                _mathMLHelper.handleMathMLtag(this, MATHML_STEP_NODE_ENTERED, el_NULL);
            }
        }
    #endif
}

ldomNode * ldomDocumentWriter::OnTagOpen( const lChar32 * nsname, const lChar32 * tagname )
{
    //logfile << "ldomDocumentWriter::OnTagOpen() [" << nsname << ":" << tagname << "]";
    //CRLog::trace("OnTagOpen(%s)", UnicodeToUtf8(lString32(tagname)).c_str());
    lUInt16 id = _document->getElementNameIndex(tagname);
    lUInt16 nsid = (nsname && nsname[0]) ? _document->getNsNameIndex(nsname) : 0;

    #if MATHML_SUPPORT==1
        if ( (_currNode && _currNode->_insideMathML) || (id == el_math && _document->isDefStyleSet()) ) {
            // This may create a wrapping mathBox around this new element
            _mathMLHelper.handleMathMLtag(this, MATHML_STEP_BEFORE_NEW_CHILD, id);
        }
    #endif

    // Set a flag for OnText to accumulate the content of any <HEAD><STYLE>
    if ( id == el_style && _currNode && _currNode->getElement()->getNodeId() == el_head ) {
        _inHeadStyle = true;
    }

    // For EPUB, when ldomDocumentWriter is driven by ldomDocumentFragmentWriter:
    // if we see a BODY coming and we are a DocFragment, its time to apply the
    // styles set to the DocFragment before switching to BODY (so the styles can
    // be applied to BODY)
    if (id == el_body && _currNode && _currNode->_element->getNodeId() == el_DocFragment) {
        _currNode->_stylesheetIsSet = _currNode->getElement()->applyNodeStylesheet();
        // _stylesheetIsSet will be used to pop() the stylesheet when
        // leaving/destroying this DocFragment ldomElementWriter
        if (_currNode->_stylesheetIsSet) {
            // If there's a stylesheet, re-init the styles of the parent DocFragment,
            // which has taken  the place of the initial <HTML>: stylesheet for EPUBs
            // have had CSS declarations targeting a <html> set to target <DocFragment>.
            // The <BODY> we will be creating may inherit styles from the re-styled <HTML>.
            _currNode->_element->initNodeStyle();
        }
    }

    //if ( id==_stopTagId ) {
        //CRLog::trace("stop tag found, stopping...");
    //    _parser->Stop();
    //}
    _currNode = new ldomElementWriter( _document, nsid, id, _currNode );
    _flags = _currNode->getFlags();
    //logfile << " !o!\n";
    //return _currNode->getElement();
    return _currNode->getElement();
}

ldomDocumentWriter::~ldomDocumentWriter()
{
    while (_currNode)
        _currNode = pop( _currNode, _currNode->getElement()->getNodeId() );
#if BUILD_LITE!=1
    if ( _document->isDefStyleSet() ) {
        if ( _popStyleOnFinish )
            // pop any added styles to the original stylesheet so we get
            // the original one back and avoid a stylesheet hash mismatch
            _document->getStyleSheet()->pop();
        // Not sure why we would do that at end of parsing, but ok: it's
        // not recursive, so not expensive:
        _document->getRootNode()->initNodeStyle();
        _document->getRootNode()->initNodeFont();
        //if ( !_document->validateDocument() )
        //    CRLog::error("*** document style validation failed!!!");
        _document->updateRenderContext();
        _document->dumpStatistics();
        if ( _document->_nodeStylesInvalidIfLoadingReasons ) {
            if ( _document->_nodeStylesInvalidIfLoadingReasons & NODE_STYLES_INVALID_PECULIAR_CSS_PSEUDOCLASSES ) {
                // Some pseudoclass like :last-child has been met which has set this flag
                printf("CRE: document loaded, but styles re-init needed (cause: peculiar CSS pseudoclasses met)\n");
            }
            if ( _document->_nodeStylesInvalidIfLoadingReasons & NODE_STYLES_INVALID_PECULIAR_CSS_INNER_CONTENT_CHECK ) {
                // Some CSS selector like private syntax [_*=text] (or :has(), once we support it) has been met which has set this flag
                printf("CRE: document loaded, but styles re-init needed (cause: peculiar CSS inner content check met)\n");
            }
            if ( _document->_nodeStylesInvalidIfLoadingReasons & NODE_STYLES_INVALID_FOSTER_PARENTING_OF_INVALID_TABLE_ELEMENT ) {
                // With the HTML parser, foster parenting of invalid element in tables
                printf("CRE: document loaded, but styles re-init needed (cause: foster parenting of invalid element in tables)\n");
            }
            if ( _document->_nodeStylesInvalidIfLoadingReasons & NODE_STYLES_INVALID_INHERITED_PROPERTY_SET_ON_BOXING_ELEMENT ) {
                printf("CRE: document loaded, but styles re-init needed (cause: inheritable styles set on boxing elements)\n");
            }
            _document->_nodeStylesInvalidIfLoadingReasons = 0; // show this message only once
            _document->forceReinitStyles();
        }
        if ( _document->hasRenderData() ) {
            // We have created some RenderRectAccessors, to cache some CSS check results
            // (i.e. :nth-child(), :last-of-type...): we should clean them.
            // (We do that here for after the initial loading phase - on re-renderings,
            // this is done in updateRendMethod() called by initNodeRendMethodRecursive()
            // on all nodes.)
            _document->getRootNode()->clearRenderDataRecursive();
        }
        _document->_parsing = false; // done parsing
    }

#endif
}

void ldomDocumentWriter::OnTagClose( const lChar32 *, const lChar32 * tagname, bool self_closing_tag )
{
    //logfile << "ldomDocumentWriter::OnTagClose() [" << nsname << ":" << tagname << "]";
    if (!_currNode || !_currNode->getElement())
    {
        _errFlag = true;
        //logfile << " !c-err!\n";
        return;
    }

    //lUInt16 nsid = (nsname && nsname[0]) ? _document->getNsNameIndex(nsname) : 0;
    lUInt16 curNodeId = _currNode->getElement()->getNodeId();
    lUInt16 id = _document->getElementNameIndex(tagname);
    _errFlag |= (id != curNodeId); // (we seem to not do anything with _errFlag)
    // We should expect the tagname we got to be the same as curNode's element name,
    // but it looks like we may get an upper closing tag, that pop() below might
    // handle. So, here below, we check that both id and curNodeId match the
    // element id we check for.

    if ( id == el_style && curNodeId == el_style )
        _inHeadStyle = false;

    // Parse <link rel="stylesheet">, put the css file link in _stylesheetLinks.
    // They will be added to <body><stylesheet> when we meet <BODY>
    // (duplicated in ldomDocumentWriterFilter::OnTagClose)
    if ( id == el_link && curNodeId == el_link ) { // link node
        ldomNode * n = _currNode->getElement();
        if ( n->getParentNode() && n->getParentNode()->getNodeId() == el_head && n->getAttributeValueLC(attr_rel) == U"stylesheet"
                    && ( n->getAttributeValueLC(attr_type) == U"text/css" || n->getAttributeValueLC(attr_type).empty() ) ) {
            lString32 href = n->getAttributeValue(attr_href);
            lString32 stylesheetFile = LVCombinePaths( _document->getCodeBase(), href );
            CRLog::debug("Internal stylesheet file: %s", LCSTR(stylesheetFile));
            // We no more apply it immediately: it will be when <BODY> is met
            // _document->setDocStylesheetFileName(stylesheetFile);
            // _document->applyDocumentStyleSheet();
            _stylesheetLinks.add(stylesheetFile);
            _stylesheetLinksMediaConditions.add( n->getAttributeValue(attr_media) ); // empty string if no attribute
        }
    }

    #if MATHML_SUPPORT==1
        if ( _currNode->_insideMathML ) {
            if ( _mathMLHelper.handleMathMLtag(this, MATHML_STEP_NODE_CLOSING, id) ) {
                // curnode may have changed
                curNodeId = _currNode->getElement()->getNodeId();
                id = tagname ? _document->getElementNameIndex(tagname) : curNodeId;
                _errFlag |= (id != curNodeId); // (we seem to not do anything with _errFlag)
            }
        }
    #endif

    _currNode = pop( _currNode, id );
        // _currNode is now the parent

    #if MATHML_SUPPORT==1
        if ( _currNode->_insideMathML ) {
            // This may close wrapping mathBoxes
            _mathMLHelper.handleMathMLtag(this, MATHML_STEP_NODE_CLOSED, id);
        }
    #endif

    if ( _currNode )
        _flags = _currNode->getFlags();

    if ( id==_stopTagId ) {
        //CRLog::trace("stop tag found, stopping...");
        _parser->Stop();
    }

    // For EPUB/HTML, this is now dealt with in :OnTagBody(), just before creating this <stylesheet> tag.
    // But for FB2, where we have:
    //   <FictionBook>
    //     <stylesheet type="text/css">
    //       some css
    //     </stylesheet>
    //     <p>...
    //     other content
    //   </FictionBook>
    // we need to apply the <stylesheet> content we have just left, so it applies
    // to the coming up content.
    // We check the parent we have just pop'ed is a <FictionBook>.
    // Caveat: any style set on the <FictionBook> element itself won't be applied now
    // in this loading phase (as we have already set its style) - but it will apply
    // on re-renderings.
    if ( id == el_stylesheet && _currNode && _currNode->getElement()->getNodeId() == el_FictionBook ) {
        //CRLog::trace("</stylesheet> found");
#if BUILD_LITE!=1
        if ( !_popStyleOnFinish && _document->getDocFlag(DOC_FLAG_ENABLE_INTERNAL_STYLES) ) {
            //CRLog::trace("saving current stylesheet before applying of document stylesheet");
            _document->getStyleSheet()->push();
            _popStyleOnFinish = true;
            _document->applyDocumentStyleSheet();
        }
#endif
    }

    //logfile << " !c!\n";
}

void ldomDocumentWriter::OnAttribute( const lChar32 * nsname, const lChar32 * attrname, const lChar32 * attrvalue )
{
    //logfile << "ldomDocumentWriter::OnAttribute() [" << nsname << ":" << attrname << "]";
    lUInt16 attr_ns = (nsname && nsname[0]) ? _document->getNsNameIndex( nsname ) : 0;
    lUInt16 attr_id = (attrname && attrname[0]) ? _document->getAttrNameIndex( attrname ) : 0;

    if ( attr_id == attr_class ) { // class="something" in an ldomDocument
        // To make it less expensive in LVCssSelectorRule::check() when checking classname
        // selectors for a class attribute with multiple classnames (separated by spaces),
        // we append a space now if there is any inside attrvalue (we are provided with it
        // trimmed, so a trailing space will mean there is an inner space)
        lChar32 * c = (lChar32*)attrvalue;
        for ( ; *c != 0; c++) {
            if ( *c == U' ' ) { // There is at least one space
                lString32 new_value = lString32(attrvalue);
                new_value.append(U" ");
                _currNode->addAttribute( attr_ns, attr_id, new_value.c_str() );
                return;
            }
        }
    }

    _currNode->addAttribute( attr_ns, attr_id, attrvalue );

    //logfile << " !a!\n";
}

void ldomDocumentWriter::OnText( const lChar32 * text, int len, lUInt32 flags )
{
    //logfile << "ldomDocumentWriter::OnText() fpos=" << fpos;

    // Accumulate <HEAD><STYLE> content
    if (_inHeadStyle) {
        _headStyleText << lString32(text, len);
        return;
    }

    if (_currNode)
    {
        if ( (_flags & XML_FLAG_NO_SPACE_TEXT)
             && IsEmptySpace(text, len)  && !(flags & TXTFLG_PRE))
             return;
        #if MATHML_SUPPORT==1
            if ( _currNode->_insideMathML ) {
                lString32 math_text = _mathMLHelper.getMathMLAdjustedText(_currNode->getElement(), text, len);
                if ( !math_text.empty() ) {
                    _mathMLHelper.handleMathMLtag(this, MATHML_STEP_BEFORE_NEW_CHILD, el_NULL);
                    _currNode->onText( math_text.c_str(), math_text.length(), flags );
                }
                return;
            }
        #endif
        ldomNode * node = _currNode->_element;
        if ( node->getNodeId() == el_object ) {
            // <object> doesn't allow text (see fb2def.h), but its text is its fallback
            // content: keep it, unless we are going to show this object as an image.
            // (Ignore leading whitespace, so an object with only that stays childless,
            // see ldomNode::isImage().)
            if ( node->getChildCount()==0 && IsEmptySpace(text, len) )
                return;
            lString32 type = node->getAttributeValueLC(attr_type);
            bool is_image = IsDrawableImageType(type);
            if ( type.empty() ) { // type= is optional: guess from data=
                lString32 data = node->getAttributeValueLC(attr_data);
                is_image = data.startsWith(U"data:image/") || data.endsWith(U".jpg") || data.endsWith(U".jpeg")
                        || data.endsWith(U".png") || data.endsWith(U".gif") || data.endsWith(U".svg")
                        || data.endsWith(U".webp");
            }
            if ( !is_image )
                _currNode->onText( text, len, flags );
            return;
        }
        if (_currNode->_allowText)
            _currNode->onText( text, len, flags );
    }
    //logfile << " !t!\n";
}

void ldomDocumentWriter::OnEncoding( const lChar32 *, const lChar32 *)
{
}

ldomDocumentWriter::ldomDocumentWriter(ldomDocument * document, bool headerOnly)
    : _document(document), _currNode(NULL), _errFlag(false), _headerOnly(headerOnly), _popStyleOnFinish(false), _flags(0), _inHeadStyle(false)
{
    _headStyleText.clear();
    _stylesheetLinks.clear();
    _stylesheetLinksMediaConditions.clear();
    _stopTagId = 0xFFFE;
    IS_FIRST_BODY = true;
    _document->_parsing = true;

#if BUILD_LITE!=1
    if ( _document->isDefStyleSet() ) {
        _document->getRootNode()->initNodeStyle();
        _document->getRootNode()->setRendMethod(erm_block);
    }
#endif

    //CRLog::trace("ldomDocumentWriter() headerOnly=%s", _headerOnly?"true":"false");
}


bool FindNextNode( ldomNode * & node, ldomNode * root )
{
    if ( node->getChildCount()>0 ) {
        // first child
        node = node->getChildNode(0);
        return true;
    }
    if (node->isRoot() || node == root )
        return false; // root node reached
    int index = node->getNodeIndex();
    ldomNode * parent = node->getParentNode();
    while (parent)
    {
        if ( index < (int)parent->getChildCount()-1 ) {
            // next sibling
            node = parent->getChildNode( index + 1 );
            return true;
        }
        if (parent->isRoot() || parent == root )
            return false; // root node reached
        // up one level
        index = parent->getNodeIndex();
        parent = parent->getParentNode();
    }
    //if ( node->getNodeType() == LXML_TEXT_NODE )
    return false;
}

// base64 decode table
static const signed char base64_decode_table[] = {
   -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, //0..15
   -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, //16..31   10
   -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63, //32..47   20
   52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1, //48..63   30
   -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14, //64..79   40
   15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1, //80..95   50
   -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40, //INDEX2..111  60
   41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1  //112..127 70
};

#define BASE64_BUF_SIZE 128
class LVBase64NodeStream : public LVNamedStream
{
private:
    ldomNode *  m_elem;
    ldomNode *  m_curr_node;
    lString32   m_curr_text;
    int         m_text_pos;
    lvsize_t    m_size;
    lvpos_t     m_pos;

    int         m_iteration;
    lUInt32     m_value;

    lUInt8      m_bytes[BASE64_BUF_SIZE];
    int         m_bytes_count;
    int         m_bytes_pos;

    int readNextBytes()
    {
        int bytesRead = 0;
        bool flgEof = false;
        while ( bytesRead == 0 && !flgEof )
        {
            while ( m_text_pos >= (int)m_curr_text.length() )
            {
                if ( !findNextTextNode() )
                    return bytesRead;
            }
            int len = m_curr_text.length();
            const lChar32 * txt = m_curr_text.c_str();
            for ( ; m_text_pos<len && m_bytes_count < BASE64_BUF_SIZE - 3; m_text_pos++ )
            {
                lChar32 ch = txt[ m_text_pos ];
                if ( ch < 128 )
                {
                    if ( ch == '=' )
                    {
                        // end of stream
                        if ( m_iteration == 2 )
                        {
                            m_bytes[m_bytes_count++] = (lUInt8)((m_value>>4) & 0xFF);
                            bytesRead++;
                        }
                        else if ( m_iteration == 3 )
                        {
                            m_bytes[m_bytes_count++] = (lUInt8)((m_value>>10) & 0xFF);
                            m_bytes[m_bytes_count++] = (lUInt8)((m_value>>2) & 0xFF);
                            bytesRead += 2;
                        }
                        // stop!!!
                        //m_text_pos--;
                        m_iteration = 0;
                        flgEof = true;
                        break;
                    }
                    else
                    {
                        int k = base64_decode_table[ch];
                        if ( !(k & 0x80) ) {
                            // next base-64 digit
                            m_value = (m_value << 6) | (k);
                            m_iteration++;
                            if (m_iteration==4)
                            {
                                //
                                m_bytes[m_bytes_count++] = (lUInt8)((m_value>>16) & 0xFF);
                                m_bytes[m_bytes_count++] = (lUInt8)((m_value>>8) & 0xFF);
                                m_bytes[m_bytes_count++] = (lUInt8)((m_value>>0) & 0xFF);
                                m_iteration = 0;
                                m_value = 0;
                                bytesRead+=3;
                            }
                        } else {
                            //m_text_pos++;
                        }
                    }
                }
            }
        }
        return bytesRead;
    }

    bool findNextTextNode()
    {
        while ( FindNextNode( m_curr_node, m_elem ) ) {
            if ( m_curr_node->isText() ) {
                m_curr_text = m_curr_node->getText();
                m_text_pos = 0;
                return true;
            }
        }
        return false;
    }

    int bytesAvailable() { return m_bytes_count - m_bytes_pos; }

    bool rewind()
    {
        m_curr_node = m_elem;
        m_pos = 0;
        m_bytes_count = 0;
        m_bytes_pos = 0;
        m_iteration = 0;
        m_value = 0;
        return findNextTextNode();
    }

    bool skip( lvsize_t count )
    {
        while ( count )
        {
            if ( m_bytes_pos >= m_bytes_count )
            {
                m_bytes_pos = 0;
                m_bytes_count = 0;
                int bytesRead = readNextBytes();
                if ( bytesRead == 0 )
                    return false;
            }
            int diff = (int) (m_bytes_count - m_bytes_pos);
            if (diff > (int)count)
                diff = (int)count;
            m_pos += diff;
            count -= diff;
        }
        return true;
    }

public:
    virtual ~LVBase64NodeStream() { }
    LVBase64NodeStream( ldomNode * element )
        : m_elem(element), m_curr_node(element), m_text_pos(0), m_size(0), m_pos(0)
    {
        // calculate size
        rewind();
        m_size = bytesAvailable();
        for (;;) {
            int bytesRead = readNextBytes();
            if ( !bytesRead )
                break;
            m_bytes_count = 0;
            m_bytes_pos = 0;
            m_size += bytesRead;
        }
        // rewind
        rewind();
    }
    virtual bool Eof()
    {
        return m_pos >= m_size;
    }
    virtual lvsize_t  GetSize()
    {
        return m_size;
    }

    virtual lvpos_t GetPos()
    {
        return m_pos;
    }

    virtual lverror_t GetPos( lvpos_t * pos )
    {
        if (pos)
            *pos = m_pos;
        return LVERR_OK;
    }

    virtual lverror_t Seek(lvoffset_t offset, lvseek_origin_t origin, lvpos_t* newPos)
    {
        lvpos_t npos = 0;
        lvpos_t currpos = GetPos();
        switch (origin) {
        case LVSEEK_SET:
            npos = offset;
            break;
        case LVSEEK_CUR:
            npos = currpos + offset;
            break;
        case LVSEEK_END:
            npos = m_size + offset;
            break;
        }
        if (npos > m_size)
            return LVERR_FAIL;
        if ( npos != currpos )
        {
            if (npos < currpos)
            {
                if ( !rewind() || !skip(npos) )
                    return LVERR_FAIL;
            }
            else
            {
                skip( npos - currpos );
            }
        }
        if (newPos)
            *newPos = npos;
        return LVERR_OK;
    }
    virtual lverror_t Write(const void*, lvsize_t, lvsize_t*)
    {
        return LVERR_NOTIMPL;
    }
    virtual lverror_t Read(void* buf, lvsize_t size, lvsize_t* pBytesRead)
    {
        lvsize_t bytesRead = 0;
        //fprintf( stderr, "Read()\n" );

        lUInt8 * out = (lUInt8 *)buf;

        while (size>0)
        {
            int sz = bytesAvailable();
            if (!sz) {
                m_bytes_pos = m_bytes_count = 0;
                sz = readNextBytes();
                if (!sz) {
                    if ( !bytesRead || m_pos!=m_size) //
                        return LVERR_FAIL;
                    break;
                }
            }
            if (sz>(int)size)
                sz = (int)size;
            for (int i=0; i<sz; i++)
                *out++ = m_bytes[m_bytes_pos++];
            size -= sz;
            bytesRead += sz;
            m_pos += sz;
        }

        if (pBytesRead)
            *pBytesRead = bytesRead;
        //fprintf( stderr, "    %d bytes read...\n", (int)bytesRead );
        return LVERR_OK;
    }
    virtual lverror_t SetSize(lvsize_t)
    {
        return LVERR_NOTIMPL;
    }
};

img_scaling_option_t::img_scaling_option_t()
{
    mode = (MAX_IMAGE_SCALE_MUL>1) ? (ARBITRARY_IMAGE_SCALE_ENABLED==1 ? IMG_FREE_SCALING : IMG_INTEGER_SCALING) : IMG_NO_SCALE;
    max_scale = (MAX_IMAGE_SCALE_MUL>1) ? MAX_IMAGE_SCALE_MUL : 1;
}

img_scaling_options_t::img_scaling_options_t()
{
    img_scaling_option_t option;
    zoom_in_inline = option;
    zoom_in_block = option;
    zoom_out_inline = option;
    zoom_out_block = option;
}

#define FONT_SIZE_BIG 32
#define FONT_SIZE_VERY_BIG 50
static bool updateScalingOption( img_scaling_option_t & v, CRPropRef props, int fontSize, bool zoomin, bool isInline )
{
    lString8 propName("crengine.image.scaling.");
    propName << (zoomin ? "zoomin." : "zoomout.");
    propName << (isInline ? "inline." : "block.");
    lString8 propNameMode = propName + "mode";
    lString8 propNameScale = propName + "scale";
    img_scaling_option_t def;
    int currMode = props->getIntDef(propNameMode.c_str(), (int)def.mode);
    int currScale = props->getIntDef(propNameScale.c_str(), (int)def.max_scale);
    if ( currScale==0 ) {
        if ( fontSize>=FONT_SIZE_VERY_BIG )
            currScale = 3;
        else if ( fontSize>=FONT_SIZE_BIG )
            currScale = 2;
        else
            currScale = 1;
    }
    if ( currScale==1 )
        currMode = 0;
    bool updated = false;
    if ( v.max_scale!=currScale ) {
        updated = true;
        v.max_scale = currScale;
    }
    if ( v.mode!=(img_scaling_mode_t)currMode ) {
        updated = true;
        v.mode = (img_scaling_mode_t)currMode;
    }
    props->setIntDef(propNameMode.c_str(), currMode);
    props->setIntDef(propNameScale.c_str(), currScale);
    return updated;
}

/// returns true if any changes occured
bool img_scaling_options_t::update( CRPropRef props, int fontSize )
{
    bool updated = false;
    updated = updateScalingOption( zoom_in_inline, props, fontSize, true, true ) || updated;
    updated = updateScalingOption( zoom_in_block, props, fontSize, true, false ) || updated;
    updated = updateScalingOption( zoom_out_inline, props, fontSize, false, true ) || updated;
    updated = updateScalingOption( zoom_out_block, props, fontSize, false, false ) || updated;
    return updated;
}

xpath_step_t ParseXPathStep( const lChar32 * &path, lString32 & name, int & index )
{
    int pos = 0;
    const lChar32 * s = path;
    //int len = path.GetLength();
    name.clear();
    index = -1;
    int flgPrefix = 0;
    if (s && s[pos]) {
        lChar32 ch = s[pos];
        // prefix: none, '/' or '.'
        if (ch=='/') {
            flgPrefix = 1;
            ch = s[++pos];
        } else if (ch=='.') {
            flgPrefix = 2;
            ch = s[++pos];
        }
        int nstart = pos;
        if (ch>='0' && ch<='9') {
            // node or point index
            pos++;
            while (s[pos]>='0' && s[pos]<='9')
                pos++;
            if (s[pos] && s[pos]!='/' && s[pos]!='.')
                return xpath_step_error;
            lString32 sindex( path+nstart, pos-nstart );
            index = sindex.atoi();
            if (index<((flgPrefix==2)?0:1))
                return xpath_step_error;
            path += pos;
            return (flgPrefix==2) ? xpath_step_point : xpath_step_nodeindex;
        }
        while (s[pos] && s[pos]!='[' && s[pos]!='/' && s[pos]!='.')
            pos++;
        if (pos==nstart)
            return xpath_step_error;
        name = lString32( path+ nstart, pos-nstart );
        if (s[pos]=='[') {
            // index
            pos++;
            int istart = pos;
            while (s[pos] && s[pos]!=']' && s[pos]!='/' && s[pos]!='.')
                pos++;
            if (!s[pos] || pos==istart)
                return xpath_step_error;

            lString32 sindex( path+istart, pos-istart );
            index = sindex.atoi();
            pos++;
        }
        if (!s[pos] || s[pos]=='/' || s[pos]=='.') {
            path += pos;
            return (name == "text()") ? xpath_step_text : xpath_step_element; // OK!
        }
        return xpath_step_error; // error
    }
    return xpath_step_error;
}


/// get pointer for relative path
ldomXPointer ldomXPointer::relative( lString32 relativePath )
{
    return getDocument()->createXPointer( getNode(), relativePath );
}
/// create xpointer from pointer string
ldomXPointer ldomDocument::createXPointer( const lString32 & xPointerStr )
{
    if ( xPointerStr[0]=='#' ) {
        lString32 id = xPointerStr.substr(1);
        lUInt32 idid = getAttrValueIndex(id.c_str());
        lInt32 nodeIndex;
        if ( _idNodeMap.get(idid, nodeIndex) ) {
            ldomNode * node = getTinyNode(nodeIndex);
            if ( node && node->isElement() ) {
                return ldomXPointer(node, -1);
            }
        }
        return ldomXPointer();
    }
    return createXPointer( getRootNode(), xPointerStr );
}

#if BUILD_LITE!=1

/// return parent final node, if found
ldomNode * ldomXPointer::getFinalNode() const
{
    ldomNode * node = getNode();
    for (;;) {
        if ( !node )
            return NULL;
        if ( node->getRendMethod()==erm_final )
            return node;
        node = node->getParentNode();
    }
}

/// return true is this node is a final node
bool ldomXPointer::isFinalNode() const
{
    ldomNode * node = getNode();
    if ( !node )
        return false;
    if ( node->getRendMethod()==erm_final )
        return true;
    return false;
}

static ldomNode * findCloneNodeBySource(ldomNode * root, ldomNode * source)
{
    if ( !root || !source )
        return NULL;
    ldomNode * n = root;
    int index = 0;
    while ( true ) {
        if ( index == 0 && n->getNodeId() == el_cloneNode && n->getCloneNodeSource() == source ) {
            return n;
        }
        if ( index < n->getChildCount() ) {
            n = n->getChildNode(index);
            index = 0;
            continue;
        }
        index = n->getNodeIndex() + 1;
        if ( n == root ) {
            break;
        }
        n = n->getParentNode();
    }
    return NULL;
}

static ldomNode * findFirstLineCloneForNode(ldomNode * node)
{
    if ( !node )
        return NULL;
    ldomNode * current = node;
    ldomNode * ancestor = node;
    while ( ancestor ) {
        if ( !ancestor->hasAttribute(attr_HasFirstLine) ) {
            ancestor = ancestor->getParentNode();
            continue;
        }
        ldomNode * firstLineElem = ancestor->getUnboxedFirstChild(true, el_pseudoElem);
        if ( !firstLineElem || !firstLineElem->hasAttribute(attr_FirstLine) ) {
            ancestor = ancestor->getParentNode();
            continue;
        }
        ldomNode * clone = findCloneNodeBySource(firstLineElem, current);
        if ( !clone ) {
            ancestor = ancestor->getParentNode();
            continue;
        }
        // Continue from the clone we just found so outer ::first-line ancestors
        // can resolve clone-of-clone chains for nested first-line content.
        current = clone;
        ancestor = current->getParentNode();
    }
    return current != node ? current : NULL;
}

/// create xpointer from doc point
// (This should always returns a xpointer to the source node: when around a ::first-line,
// whether we are on the first line and actually on a cloneNode or a second line and on
// the original source node, it would return the source node.)
ldomXPointer ldomDocument::createXPointer( lvPoint pt, int direction, bool strictBounds, ldomNode * fromNode )
{
    //
    lvPoint orig_pt = lvPoint(pt);
    ldomXPointer ptr;
    if ( !getRootNode() )
        return ptr;
    ldomNode * startNode;
    if ( fromNode ) {
        // Start looking from the fromNode provided - only used when we are
        // looking inside a floatBox or an inlineBox below and we have this
        // recursive call to createXPointer().
        // Even with a provided fromNode, pt must be provided in full absolute
        // coordinates. But we need to give to startNode->elementFromPoint()
        // a pt with coordinates relative to fromNode.
        // And because elementFromPoint() uses the fmt x/y offsets of the
        // start node (relative to the containing final block), we would
        // need to have pt relative to that containing final block - and so,
        // we'd need to lookup the final node from here (or have it provided
        // as an additional parameter if it's known by caller).
        // But because we're called only for floatBox and inlineBox, which
        // have only a single child, we can use the trick of calling
        // ->elementFromPoint() on that first child, while still getting
        // pt relative to fromNode itself:
        startNode = fromNode->getChildNode(0);
        lvRect rc;
        fromNode->getAbsRect( rc, true );
        pt.x -= rc.left;
        pt.y -= rc.top;
    }
    else {
        startNode = getRootNode();
    }
    ldomNode * finalNode = startNode->elementFromPoint( pt, direction );
    if ( fromNode )
        pt = orig_pt; // restore orig pt
    if ( !finalNode ) {
        // printf("no finalNode found from %s\n", UnicodeToLocal(ldomXPointer(fromNode, 0).toString()).c_str());
        // No node found, return start or end of document if pt overflows it, otherwise NULL
        if ( pt.y >= getFullHeight()) {
            ldomNode * node = getRootNode()->getLastTextChild();
            return ldomXPointer(node,node ? node->getText().length() : 0);
        } else if ( pt.y <= 0 ) {
            ldomNode * node = getRootNode()->getFirstTextChild();
            return ldomXPointer(node, 0);
        }
        CRLog::trace("not final node");
        return ptr;
    }
    // printf("finalNode %s\n", UnicodeToLocal(ldomXPointer(finalNode, 0).toString()).c_str());

    lvdom_element_render_method rm = finalNode->getRendMethod();
    if ( rm != erm_final ) {
        // Not final, return XPointer to first or last child
        lvRect rc;
        finalNode->getAbsRect( rc );
        if ( pt.y < (rc.bottom + rc.top) / 2 )
            return ldomXPointer( finalNode, 0 );
        else
            return ldomXPointer( finalNode, finalNode->getChildCount() );
    }

    // Final node found
    // Adjust pt in coordinates of the FormattedText
    RenderRectAccessor fmt( finalNode );
    lvRect rc;
    // When in enhanced rendering mode, we can get the FormattedText coordinates
    // and its width (inner_width) directly
    finalNode->getAbsRect( rc, true ); // inner=true
    pt.x -= rc.left;
    pt.y -= rc.top;
    int inner_width;
    if ( RENDER_RECT_HAS_FLAG(fmt, INNER_FIELDS_SET) ) {
        inner_width = fmt.getInnerWidth();
    }
    else {
        // In legacy mode, we just got the erm_final coordinates, and we must
        // compute and remove left/top border and padding (using rc.width() as
        // the base for % is wrong here, and so is rc.height() for padding top)
        int padding_left = measureBorder(finalNode,3)+lengthToPx(finalNode, finalNode->getStyle()->padding[0],rc.width());
        int padding_right = measureBorder(finalNode,1)+lengthToPx(finalNode, finalNode->getStyle()->padding[1],rc.width());
        int padding_top = measureBorder(finalNode,0)+lengthToPx(finalNode, finalNode->getStyle()->padding[2],rc.height());
        pt.x -= padding_left;
        pt.y -= padding_top;
        // As well as the inner width
        inner_width  = fmt.getWidth() - padding_left - padding_right;
    }

    // Get the formatted text, so we can look for 'pt' line by line, word by word,
    // (and embedded float by embedded float if there are some).
    LFormattedTextRef txtform;
    {
        // This will possibly return it from CVRendBlockCache
        finalNode->renderFinalBlock( txtform, &fmt, inner_width );
    }

    // Note: pt may be on the first-line of a ::first-line paragraph,
    // the word we will find may have as ->object a cloneNode.
    // The xpointer we will return will reference the effective source node
    // (too early to guarantee that, but it feels we won't ever return
    // a xpointer to a cloneNode).

    // First, look if pt happens to be in some float
    // (this may not work with floats with negative margins)
    int fcount = txtform->GetFloatCount();
    for (int f=0; f<fcount; f++) {
        const embedded_float_t * flt = txtform->GetFloatInfo(f);
        // Ignore fake floats (no srctext) made from outer floats footprint
        if ( flt->srctext == NULL )
            continue;
        if (pt.x >= flt->x && pt.x < flt->x + flt->width && pt.y >= flt->y && pt.y < flt->y + (int)flt->height ) {
            // pt is inside this float.
            // (For floats in ::first-line, srctext->object references the original float element,
            // and never the cloneNode, so no need to use getEffectiveNode() here.)
            ldomNode * node = (ldomNode *) flt->srctext->object; // floatBox node
            ldomXPointer inside_ptr = createXPointer( orig_pt, direction, strictBounds, node );
            if ( !inside_ptr.isNull() ) {
                return inside_ptr;
            }
            // Otherwise, return xpointer to the floatNode itself
            return ldomXPointer(node, 0);
            // (Or should we let just go on looking only at the text in the original final node?)
        }
        // If no containing float, go on looking at the text of the original final node
    }

    // Then, look in oversized inlineBoxes (such as an initial-letter), which can extend
    // over later line boxes (no need to do this when !PT_DIR_EXACT).
    if ( direction == PT_DIR_EXACT ) {
        int icount = txtform->GetOversizedInlineBoxCount();
        for ( int i = 0; i < icount; i++ ) {
            const src_text_fragment_t * src = txtform->GetSrcInfo(txtform->GetOversizedInlineBoxSrcIndex(i));
            ldomNode * node = src ? (ldomNode *)src->object : NULL;
            if ( !node ) {
                continue;
            }
            lvRect boxRect;
            if ( !getInitialLetterInlineBoxInkRect(node, boxRect) ) {
                node->getAbsRect( boxRect );
            }
            if ( boxRect.isPointInside(orig_pt) ) {
                ldomXPointer inside_ptr = createXPointer( orig_pt, direction, strictBounds, node );
                if ( !inside_ptr.isNull() ) {
                    return inside_ptr;
                }
                return ldomXPointer(node->getEffectiveNode(), 0);
            }
        }
    }

    // Look at words in the rendered final node (whether it's the original
    // main final node, or the one found in a float)
    int lcount = txtform->GetLineCount();
    for ( int l = 0; l<lcount; l++ ) {
        const formatted_line_t * frmline = txtform->GetLineInfo(l);
        if ( pt.y >= (int)(frmline->y + frmline->height) && l<lcount-1 )
            continue;
        // CRLog::debug("  point (%d, %d) line found [%d]: (%d..%d)",
        //      pt.x, pt.y, l, frmline->y, frmline->y+frmline->height);
        bool line_is_bidi = frmline->flags & LTEXT_LINE_IS_BIDI;
        int wc = (int)frmline->word_count;

        if ( direction >= PT_DIR_SCAN_FORWARD_LOGICAL_FIRST || direction <= PT_DIR_SCAN_BACKWARD_LOGICAL_FIRST ) {
            // Only used by LVDocView::getBookmark(), LVDocView::getPageDocumentRange()
            // and ldomDocument::findText(), to not miss any content or text from
            // the page.
            // The SCAN_ part has been done done: a line has been found, and we want
            // to find node/chars from it in the logical (HTML) order, and not in the
            // visual order (that PT_DIR_SCAN_FORWARD/PT_DIR_SCAN_BACKWARD do), which
            // might not be the same in bidi lines:
            bool find_first = direction == PT_DIR_SCAN_FORWARD_LOGICAL_FIRST ||
                              direction == PT_DIR_SCAN_BACKWARD_LOGICAL_FIRST;
                         // so, false when PT_DIR_SCAN_FORWARD_LOGICAL_LAST
                         //             or PT_DIR_SCAN_BACKWARD_LOGICAL_LAST

            const formatted_word_t * word = NULL;
            for ( int w=0; w<wc; w++ ) {
                const formatted_word_t * tmpword = &frmline->words[w];
                const src_text_fragment_t * src = txtform->GetSrcInfo(tmpword->src_text_index);
                ldomNode * node = (ldomNode *)src->object;
                if ( !node ) // ignore crengine added text (spacing, list item bullets...)
                    continue;
                if ( tmpword->flags & LTEXT_WORD_IS_PAD ) { // ignore inline padding
                    continue;
                }
                if ( !line_is_bidi ) {
                    word = tmpword;
                    if ( find_first )
                        break; // found logical first real word
                    // otherwise, go to the end, word will be logical last real word
                }
                else {
                    if (!word) { // first word seen: first candidate
                        word = tmpword;
                    }
                    else { // compare current word to the current candidate
                        if ( find_first && tmpword->src_text_index < word->src_text_index ) {
                            word = tmpword;
                        }
                        else if ( !find_first && tmpword->src_text_index > word->src_text_index ) {
                            word = tmpword;
                        }
                        else if (tmpword->src_text_index == word->src_text_index ) {
                            // (Same src_text_fragment_t, same src->t.offset, skip in when comparing)
                            if ( find_first && tmpword->t.start < word->t.start ) {
                                word = tmpword;
                            }
                            else if ( !find_first && tmpword->t.start > word->t.start ) {
                                word = tmpword;
                            }
                        }
                    }
                }
            }
            if ( !word ) // no word: no xpointer (should not happen?)
                return ptr;
            // Found right word/image
            const src_text_fragment_t * src = txtform->GetSrcInfo(word->src_text_index);
            ldomNode * node = (ldomNode *)src->object;
            if ( word->flags & LTEXT_WORD_IS_INLINE_BOX ) {
                // pt is inside this inline-block inlineBox node
                ldomXPointer inside_ptr = createXPointer( orig_pt, direction, strictBounds, node );
                if ( !inside_ptr.isNull() ) {
                    return inside_ptr;
                }
                // Otherwise, return xpointer to the inlineBox itself
                return ldomXPointer(node->getEffectiveNode(), 0);
            }
            if ( word->flags & LTEXT_WORD_IS_IMAGE ) {
                // (We don't pass images as cloneNode, but be consistent)
                return ldomXPointer(node->getEffectiveNode(), 0);
            }
            // It is a word
            // If it happens to be a pseudoElem[FirstLetter], we will want to return a xpointer
            // to the original source text node (as if there was no ::first-letter)
            ldomNode * firstLetterTextNode = NULL;
            if ( node->getEffectiveNodeId() == el_pseudoElem && node->hasEffectiveAttribute(attr_FirstLetter) ) {
                firstLetterTextNode = node->getEffectiveFirstLetterTextNode();
            }
            if ( find_first ) { // return xpointer to logical start of word
                if ( firstLetterTextNode )
                    return ldomXPointer( firstLetterTextNode->getEffectiveNode(), word->t.start );
                if ( node->isEffectiveElement() ) // (see comment about <br/><br/> below)
                    return ldomXPointer(node->getEffectiveNode(), 0);
                return ldomXPointer( node->getEffectiveNode(), word->t.start );
            }
            else { // return xpointer to logical end of word
                if ( firstLetterTextNode )
                    return ldomXPointer( firstLetterTextNode->getEffectiveNode(), word->t.start + word->t.len );
                if ( node->isEffectiveElement() )
                    return ldomXPointer(node->getEffectiveNode(), 0);
                return ldomXPointer( node->getEffectiveNode(), word->t.start + word->t.len );
            }
        }

        // Found line, searching for word (words are in visual order)
        int x = pt.x - frmline->x;
        // frmline->x is text indentation (+ possibly leading space if text
        // centered or right aligned)
        if (strictBounds) {
            if (x < 0 || x > frmline->width) { // pt is before or after formatted text: nothing there
                return ptr;
            }
        }

        for ( int w=0; w<wc; w++ ) {
            const formatted_word_t * word = &frmline->words[w];
            /* Previously, we had:
            if ( ( !line_is_bidi && x < word->x + word->width ) ||
                 ( line_is_bidi && x >= word->x && x < word->x + word->width ) ||
                 ( w == wc-1 ) )
            */
            // Words are in visual order, we don't need at this point to care about bidi.
            // Also with text justification, words may have blank between them that are not part
            // of any word: we now check x against next word start (instead of word->width) so a
            // blank will be handled as part of the previous word (like the real space char
            // following a word is).
            int next_word_x = w<wc-1 ? frmline->words[w+1].x : frmline->width;
            if ( x < next_word_x || w == wc-1 ) {
                const src_text_fragment_t * src = txtform->GetSrcInfo(word->src_text_index);
                // CRLog::debug(" word found [%d]: x=%d..%d, start=%d, len=%d  %08X",
                //      w, word->x, word->x + word->width, word->t.start, word->t.len, src->object);

                ldomNode * node = (ldomNode *)src->object;
                if ( !node ) // Ignore crengine added text (spacing, list item bullets...)
                    continue;

                if ( word->flags & LTEXT_WORD_IS_PAD ) {
                    continue;
                }
                // (For inline-boxes and images in ::first-line, srctext->object references the original
                // element or image, and never the cloneNode, so no need to use getEffectiveNode() here.)
                if ( word->flags & LTEXT_WORD_IS_INLINE_BOX ) {
                    // pt is inside this inline-block inlineBox node
                    ldomXPointer inside_ptr = createXPointer( orig_pt, direction, strictBounds, node );
                    if ( !inside_ptr.isNull() ) {
                        return inside_ptr;
                    }
                    // Otherwise, return xpointer to the inlineBox itself
                    return ldomXPointer(node->getEffectiveNode(), 0);
                }
                if ( word->flags & LTEXT_WORD_IS_IMAGE ) {
                    // Object (image)
                    #if 1
                    // return image object itself
                    return ldomXPointer(node->getEffectiveNode(), 0);
                    #else
                    return ldomXPointer( node->getParentNode(),
                        node->getNodeIndex() + (( x < word->x + word->width/2 ) ? 0 : 1) );
                    #endif
                }

                // If it happens to be a pseudoElem[FirstLetter], we will want to return a xpointer
                // to the original source text node (as if there was no ::first-letter)
                ldomNode * firstLetterTextNode = NULL;
                if ( node->getEffectiveNodeId() == el_pseudoElem && node->hasEffectiveAttribute(attr_FirstLetter) ) {
                    firstLetterTextNode = node->getEffectiveFirstLetterTextNode();
                }

                // Found word, searching for letters
                LVFont * font = (LVFont *) src->t.font;
                lUInt16 width[512];
                lUInt8 flg[512];

                // (We measure the exact text fragment that was handed to AddSourceLine(),
                // it already reflects text-transform and any ::first-letter split/substringing
                // performed at renderFinalBlock time.)
                lString32 str = src->t.text ? lString32(src->t.text, src->t.len) : lString32();

                lUInt32 hints = WORD_FLAGS_TO_FNT_FLAGS(word->flags);
                font->measureText( str.c_str()+word->t.start, word->t.len, width, flg, word->width+50, '?',
                            src->lang_cfg, src->letter_spacing + word->added_letter_spacing, false, hints);

                // In some special cases, node may be an element and not a text node (ie. on a blank
                // line caused by <br/><br/> where our word is a space generated by lvrend): below,
                // we must return node with an offset of 0 (to avoid getting xpointer like p[2]/br[3].1
                // which may fail being resolved back to the br node).
                bool word_is_rtl = word->flags & LTEXT_WORD_DIRECTION_IS_RTL;
                if ( word_is_rtl ) {
                    // See below (for LTR words) for the general idea, here adapted to RTL words
                    int pos = word->t.len; // default to after this word if we don't find better
                    if ( x >= word->x + word->width - (w==wc-1 ? 1 : 0) ) { // on the visual right of word
                        pos = 0; // logical start of RTL word
                    }
                    else { // x in inside that word
                        for ( int i=0; i<word->t.len; i++ ) {
                            // Words (RTL as LTR) indices are in logical orders, but RTL words
                            // get their measured cumulative widths from right to left
                            if ( x > word->x + word->width - width[i] ) {
                                pos = i; // We are inside that glyph
                                break;
                            }
                            // Otherwise (not sure if can happen): use the default of word->t.len:
                            // after the logical end of that RTL word
                        }
                    }
                    if ( firstLetterTextNode )
                        return ldomXPointer( firstLetterTextNode->getEffectiveNode(), word->t.start + pos );
                    if ( node->isEffectiveElement() ) // possibly some <br> or generated text not part of a text node
                        return ldomXPointer(node->getEffectiveNode(), 0);
                    // printf("word %d/%d, len=%d indice=%d (%d > %d + %d - %d)\n", w+1, wc, word->t.len,
                    //              pos, x, word->x, word->width, pos<word->t.len?width[pos]:-1);
                    return ldomXPointer( node->getEffectiveNode(), word->t.start + pos );
                }
                else {
                    int pos = word->t.len; // default to after this word if we don't find better
                    if ( x >= word->x + word->width - (w==wc-1 ? 1 : 0) ) {
                        // If x is after word->width (which may be smaller than the width[]
                        // we just measured, because of space reduction by text justification,
                        // or because it's the last word on a line whose wrapping space is
                        // removed from its width), consider we are after that word (so,
                        // pointing at the first char after that word).
                        // For the last word of the line (w==wc-1), word->width may align on the right
                        // margin, and because frontend may use windowToDocPoint(pullInPageArea=true)
                        // and get a 'x' originally in the right margin pulled on that last word right
                        // most pixel (at word->width), consider 'x' on that last pixel to be as
                        // if outside.
                        // Use the default of word->t.len
                    }
                    else { // x in inside that word
                        for ( int i=0; i<word->t.len; i++ ) {
                            if ( x < word->x + width[i] ) {
                                pos = i; // We are inside that glyph
                                break;
                                // (Note: if the word has diacritics, we have the choice to return
                                // the indice of the base char, or of the last diacritic. But we
                                // don't know if the caller wants to use that xpointer as the start
                                // or as the end. Be simple and return the base char.)
                            }
                            // Otherwise (not sure if can happen): use the default of word->t.len
                        }
                    }
                    if ( firstLetterTextNode ) {
                        return ldomXPointer( firstLetterTextNode->getEffectiveNode(), word->t.start + pos );
                    }
                    if ( node->isEffectiveElement() ) // possibly some <br> or generated text not part of a text node
                        return ldomXPointer(node->getEffectiveNode(), 0);
                    // printf("word %d/%d, len=%d indice=%d (%d < %d + %d)\n", w+1, wc, word->t.len,
                    //              pos, x, word->x, pos<word->t.len?width[pos]:-1);
                    return ldomXPointer( node->getEffectiveNode(), word->t.start + pos );
                }
                /* Previously, we returned differently whether x was in the left or in the right half of a glyph:
                if ( word_is_rtl ) {
                    for ( int i=word->t.len-1; i>=0; i-- ) {
                        int xx = ( i>0 ) ? (width[i-1] + width[i])/2 : width[i]/2;
                        xx = word->width - xx;
                        if ( x < word->x + xx ) {
                            if ( node->isElement() )
                                return ldomXPointer(node, 0);
                            return ldomXPointer( node, word->t.start + i );
                        }
                    }
                    if ( node->isElement() )
                        return ldomXPointer(node, 0);
                    return ldomXPointer( node, word->t.start );
                }
                else {
                    for ( int i=0; i<word->t.len; i++ ) {
                        int xx = ( i>0 ) ? (width[i-1] + width[i])/2 : width[i]/2;
                        if ( x < word->x + xx ) {
                            if ( node->isElement() )
                                return ldomXPointer(node, 0);
                            return ldomXPointer( node, word->t.start + i );
                        }
                    }
                    if ( node->isElement() )
                        return ldomXPointer( node, 0 );
                    return ldomXPointer( node, word->t.start + word->t.len );
                }
                */
            }
        }
    }
    if ( !strictBounds ) {
        // We had a final node, but didn't find any xpointer in its content. This might be
        // because the final node has no text nor image, ie. with just <p><span></span></p>.
        // So, return the final node itself.
        return ldomXPointer( finalNode, 0 );
    }
    return ptr;
}

/// returns coordinates of pointer inside formatted document
lvPoint ldomXPointer::toPoint(bool extended) const
{
    lvRect rc;
    if ( !getRect( rc, extended ) )
        return lvPoint(-1, -1);
    return rc.topLeft();
}

/// returns caret rectangle for pointer inside formatted document
// (with extended=true, consider paddings and borders)
// Note that extended / ldomXPointer::getRectEx() is only used (by cre.cpp)
// when dealing with hyphenated words, getting each char width, char by char.
// So we return the char width (and no more the word width) of the char
// pointed to by this XPointer (unlike ldomXRange::getRectEx() which deals
// with a range between 2 XPointers).
bool ldomXPointer::getRect(lvRect & rect, bool extended, bool adjusted, int * ctxFlags) const
{
    //CRLog::trace("ldomXPointer::getRect()");
    // Initialize ctxFlags if provided
    if ( ctxFlags )
        *ctxFlags = RECT_CTX_NONE;

    if ( isNull() )
        return false;
    ldomNode * node = getNode();
    // If provided a cloneNode, we should return the same rect as if call on its source.
    // So, get the source node: we will jump to the cloneNode if it happens to be the one
    // renderered and we should return its rect.
    node = node->getEffectiveNode();
    ldomNode * p = node->isText() ? node->getParentNode() : node;
    ldomNode * p0 = p;
    ldomNode * finalNode = NULL;
    if ( !p ) {
        //CRLog::trace("ldomXPointer::getRect() - p==NULL");
        return false;
    }
    ldomDocument* doc = p->getDocument();
    //printf("getRect( p=%08X type=%d )\n", (unsigned)p, (int)p->getNodeType() );
    if ( !doc ) {
        //CRLog::trace("ldomXPointer::getRect() - p->getDocument()==NULL");
        return false;
    }
    ldomNode * mainNode = doc->getRootNode();
    while ( p ) {
        if ( p->isEffectiveBoxingInlineBox() || p->isEffectiveFloatingBox() ) {
            RenderRectAccessor fmt( p );
            if ( RENDER_RECT_HAS_FLAG(fmt, BOX_IS_DISCARDED) ) {
                // Our inlineBox/floatBox got a clone, and it is that clone that ended up
                // being rendered (because ::first-line and actually on the first line)
                // and flagged our source with BOX_IS_DISCARDED.
                // Jump to that clone, and go on looking for its parent erm_final.
                ldomNode * cloneNode = findFirstLineCloneForNode(node);
                if ( cloneNode && cloneNode != p ) {
                    p = cloneNode->isEffectiveText() ? cloneNode->getParentNode() : cloneNode;
                    p0 = p;
                    finalNode = NULL;
                    continue;
                }
            }
        }
        int rm = p->getRendMethod();
        if ( rm == erm_final ) {
            if ( doc->getDOMVersionRequested() < 20180524 && p->getStyle()->display == css_d_list_item_legacy ) {
                // This legacy rendering of list item is now erm_final, but
                // can contain other real erm_final nodes.
                // So, if we found an erm_final, and if we find this erm_final
                // when going up, we should use it (unlike in next case).
                // (This is needed to correctly display highlights on books opened
                // with some older DOM_VERSION.)
                finalNode = p;
            }
            else {
                // With floats, we may get multiple erm_final when walking up
                // to root node: keep the first one met (but go on up to the
                // root node in case we're in some upper erm_invisible).
                if (!finalNode)
                    finalNode = p; // found final block
            }
        }
        else if ( p->getRendMethod() == erm_invisible ) {
            return false; // invisible !!!
        }
        if ( p==mainNode )
            break;
        p = p->getParentNode();
    }

    if ( finalNode==NULL ) {
        lvRect rc;
        p0->getAbsRect( rc );
        CRLog::debug("node w/o final parent: %d..%d", rc.top, rc.bottom);
    }

    if ( finalNode!=NULL ) {
        lvRect rc;
        finalNode->getAbsRect( rc, extended ); // inner=true if extended=true
        if (rc.height() == 0 && rc.width() > 0) {
            rect = rc;
            rect.bottom++;
            return true;
        }
        RenderRectAccessor fmt( finalNode );
        //if ( !fmt )
        //    return false;

        // When in enhanced rendering mode, we can get the FormattedText coordinates
        // and its width (inner_width) directly
        int inner_width;
        if ( RENDER_RECT_HAS_FLAG(fmt, INNER_FIELDS_SET) ) {
            inner_width = fmt.getInnerWidth();
            // if extended=true, we got directly the adjusted rc.top and rc.left
        }
        else {
            // In legacy mode, we just got the erm_final coordinates, and we must
            // compute and remove left/top border and padding (using rc.width() as
            // the base for % is wrong here)
            int padding_left = measureBorder(finalNode,3) + lengthToPx(finalNode, finalNode->getStyle()->padding[0], rc.width());
            int padding_right = measureBorder(finalNode,1) + lengthToPx(finalNode, finalNode->getStyle()->padding[1], rc.width());
            inner_width  = fmt.getWidth() - padding_left - padding_right;
            if (extended) {
                int padding_top = measureBorder(finalNode,0) + lengthToPx(finalNode, finalNode->getStyle()->padding[2], rc.width());
                rc.top += padding_top;
                rc.left += padding_left;
                // rc.right += padding_left; // wrong, but not used
                // rc.bottom += padding_top; // wrong, but not used
            }
        }

        // Get the formatted text, so we can look where in it is this XPointer
        LFormattedTextRef txtform;
        finalNode->renderFinalBlock( txtform, &fmt, inner_width );

        int offset = getOffset();
////        ldomXPointerEx xp(node, offset);
////        if ( !node->isText() ) {
////            //ldomXPointerEx xp(node, offset);
////            xp.nextVisibleText();
////            node = xp.getNode();
////            offset = xp.getOffset();
////        }
//        if ( node->isElement() ) {
//            if ( offset>=0 ) {
//                //
//                if ( offset>= (int)node->getChildCount() ) {
//                    node = node->getLastTextChild();
//                    if ( node )
//                        offset = node->getText().length();
//                    else
//                        return false;
//                } else {
//                    for ( int ci=offset; ci<(int)node->getChildCount(); ci++ ) {
//                        ldomNode * child = node->getChildNode( offset );
//                        ldomNode * txt = txt = child->getFirstTextChild( true );
//                        if ( txt ) {
//                            node = txt;
////                            lString32 s = txt->getText();
////                            CRLog::debug("text: [%d] '%s'", s.length(), LCSTR(s));
//                            break;
//                        }
//                    }
//                    if ( !node->isText() )
//                        return false;
//                    offset = 0;
//                }
//            }
//        }

        // text node
        int srcIndex = -1;
        int srcLen = -1;
        int lastIndex = -1;
        int lastLen = -1;
        int lastOffset = -1;
        // If txtform contains srclines from the cloned nodes (styled from ::first-line),
        // we'll find two srclines, one to use when scanning the 1st line, the other when
        // scanning the next lines
        int firstLineSrcIndex = -1;
        int laterLineSrcIndex = -1;
        ldomXPointerEx xp(node, offset);
        // printf("getRect(%s)\n", LCSTR(xp.toStringV1()));
        for ( int i=0; i<txtform->GetSrcCount(); i++ ) {
            const src_text_fragment_t * src = txtform->GetSrcInfo(i);
            bool isObject = (src->flags&LTEXT_SRC_IS_OBJECT)!=0;
            if ( isObject && src->o.objflags & LTEXT_OBJECT_IS_FLOAT ) // skip floats
                continue;
            bool is_first_line_clone = src->flags & LTEXT_IS_FIRST_LINE_CLONE;
            if ( src->object && ((ldomNode*)(src->object))->getEffectiveNode() == node ) {
                /*
                printf(" if (%x==%x || %x==%x)\n", src->object, node , ((ldomNode*)(src->object))->getEffectiveNode(), node);
                printf(" %d %s %s vs. %d\n", i, LCSTR(ldomXPointer((ldomNode*)(src->object),src->t.offset).toStringV1()),
                                    LCSTR(ldomXPointer(((ldomNode*)(src->object))->getEffectiveNode() ,src->t.offset).toStringV1()), offset); */
                // Check and handle the case of ::first-letter
                if ( src->t.offset > 0 && offset < src->t.offset) {
                    // Currently, we can only get a non-0 src->t.offset if that text
                    // node gets its first char(s) rendered as ::first-letter and
                    // only the remainig chars are to be rendered normally.
                    // (If we happen to need non-0 t.offset in other contexts, we'll
                    // have to use a src->flag bit to let it be known.)
                    // If offset < src->t.offset, we are in the first-letter part and
                    // we won't find it in this src.
                    // (It may be the src_text_fragment_t just before us, and we
                    // could use: srcIndex=i-1 , but this does not handle all
                    // cases, especially when the first-letter is a float.)
                    // So, find the pseudoElem that carries that first-letter
                    ldomNode * pseudoElem = node->getEffectiveFirstLetterPseudoElem();
                    if ( pseudoElem ) {
                        // Call us again on that pseudoElem with the same offset as provided
                        ldomXPointer xpFirstLetter(pseudoElem, offset);
                        return xpFirstLetter.getRect(rect, extended, adjusted, ctxFlags);
                        // This needs the trick in the next branch to be able to process the original text
                    }
                    // otherwise fallback to work on that node
                }
                else if ( node->getEffectiveNodeId() == el_pseudoElem && node->hasEffectiveAttribute(attr_FirstLetter) ) {
                    // We were called (by the xpFirstLetter.getRect() just above) on
                    // a pseudoElem FirstLetter. For it to get access to the text,
                    // we can just (for the code that follows) have our "node"
                    // masquerade as the original node (we are called with the
                    // original offset that will work on that text node).
                    ldomNode * textNode = node->getFirstLetterTextNode();
                    if ( textNode ) {
                        node = textNode;
                        srcIndex = i;
                        srcLen = isObject ? 0 : src->t.len;
                        // If we were on a ::first-line, we did resolve above the cloneNode to
                        // its pseudoElem: no need for the first/later LineSrcIndex gathering below.
                        break;
                    }
                }
                // Generic text node case: we found the src that came from our node
                if ( is_first_line_clone ) {
                    firstLineSrcIndex = i;
                    // srcLen should be valid for both srcIndex
                    // Don't break, we want to find the non-first-line srcIndex
                }
                else {
                    srcIndex = i;
                    if ( firstLineSrcIndex >= 0)
                        laterLineSrcIndex = i;
                    srcLen = isObject ? 0 : src->t.len;
                    break;
                }
            }
            lastIndex = i;
            lastLen =  isObject ? 0 : src->t.len;
            lastOffset = isObject ? 0 : src->t.offset;
            ldomXPointerEx xp2((ldomNode*)src->object, lastOffset);
            if ( !is_first_line_clone && xp2.compare(xp)>0 ) {
                // (Not if we are still in the first line clones segment,
                // we want to use the one from the normal segment.)
                srcIndex = i;
                srcLen = lastLen;
                offset = lastOffset;
                break;
            }
        }
        if ( srcIndex == -1 ) {
            if ( lastIndex<0 )
                return false;
            srcIndex = lastIndex;
            srcLen = lastLen;
            offset = lastOffset;
        }

        // Some state for non-linear bidi word search
        int nearestForwardSrcIndex = -1;
        int nearestForwardSrcOffset = -1;
        lvRect bestBidiRect = lvRect();
        int bestBidiRectCtxFlags = RECT_CTX_NONE;
        bool hasBestBidiRect = false;

        for ( int l = 0; l<txtform->GetLineCount(); l++ ) {
            if ( firstLineSrcIndex >= 0) {
                if ( l == 0 )
                    srcIndex = firstLineSrcIndex;
                else if ( laterLineSrcIndex >= 0 )
                    srcIndex = laterLineSrcIndex;
                // 'node' is the original text node - below when measuring/transforming,
                // we should be careful using the srcIndex's ->font and ->object node styles.
            }
            const formatted_line_t * frmline = txtform->GetLineInfo(l);
            bool line_is_bidi = frmline->flags & LTEXT_LINE_IS_BIDI;
            bool para_is_rtl = frmline->flags & LTEXT_LINE_PARA_IS_RTL;
            for ( int w=0; w<(int)frmline->word_count; w++ ) {
                const formatted_word_t * word = &frmline->words[w];
                if (word->flags & LTEXT_WORD_IS_PAD ) {
                    // Skip these as they are virtual and don't map to real nodes
                    // text indices: they won't be part of any rect
                    continue;
                }
                bool word_is_rtl = word->flags & LTEXT_WORD_DIRECTION_IS_RTL;
                bool lastWord = (l == txtform->GetLineCount() - 1
                                 && w == frmline->word_count - 1);

                if ( line_is_bidi ) {
                    int ctxFlagsBase = RECT_CTX_IN_BIDI_LINE | (para_is_rtl ? RECT_CTX_IN_RTL_PARA : 0);
                    // When line is bidi, src text nodes may be shuffled, so we can't
                    // just be done when meeting a forward src in logical order.
                    // We'd better have a dedicated searching code to not mess with
                    // the visual=logical order generic code below.
                    // todo: see if additional tweaks according to
                    // frmline->flags&LTEXT_LINE_PARA_IS_RTL may help adjusting
                    // char rects depending on it vs word_is_rtl.
                    if ( word->src_text_index>=srcIndex || lastWord ) {
                        // Found word from same or forward src line
                        if (word->src_text_index > srcIndex &&
                               ( nearestForwardSrcIndex == -1 ||
                                 word->src_text_index < nearestForwardSrcIndex ||
                                 (word->src_text_index == nearestForwardSrcIndex &&
                                    word->t.start < nearestForwardSrcOffset ) ) ) {
                            // Found some word from a forward src that is nearest than previously found one:
                            // get its start as a possible best result.
                            bestBidiRect.top = rc.top + frmline->y;
                            bestBidiRect.bottom = bestBidiRect.top + frmline->height;
                            bestBidiRectCtxFlags = ctxFlagsBase;
                            if ( word_is_rtl ) {
                                bestBidiRect.right = word->x + word->width + rc.left + frmline->x;
                                bestBidiRect.left = bestBidiRect.right - 1;
                                bestBidiRectCtxFlags |= RECT_CTX_IS_RTL;
                            }
                            else {
                                bestBidiRect.left = word->x + rc.left + frmline->x;
                                if (extended) {
                                    if (word->flags & (LTEXT_WORD_IS_IMAGE|LTEXT_WORD_IS_INLINE_BOX) && word->width > 0)
                                        bestBidiRect.right = bestBidiRect.left + word->width; // width of image
                                    else
                                        bestBidiRect.right = bestBidiRect.left + 1;
                                }
                            }
                            hasBestBidiRect = true;
                            nearestForwardSrcIndex = word->src_text_index;
                            if (word->flags & (LTEXT_WORD_IS_IMAGE|LTEXT_WORD_IS_INLINE_BOX))
                                nearestForwardSrcOffset = 0;
                            else
                                nearestForwardSrcOffset = word->t.start;
                        }
                        else if (word->src_text_index == srcIndex) {
                            // Found word in that exact source text node
                            if ( word->flags & (LTEXT_WORD_IS_IMAGE|LTEXT_WORD_IS_INLINE_BOX) ) {
                                // An image or inline-box is the single thing in its srcIndex
                                rect.top = rc.top + frmline->y;
                                rect.bottom = rect.top + frmline->height;
                                rect.left = word->x + rc.left + frmline->x;
                                if (word->width > 0)
                                    rect.right = rect.left + word->width; // width of image
                                else
                                    rect.right = rect.left + 1;
                                if ( ctxFlags ) {
                                    *ctxFlags |= ctxFlagsBase;
                                    if ( word_is_rtl )
                                        *ctxFlags |= RECT_CTX_IS_RTL;
                                }
                                return true;
                            }
                            // Target is in this text node. We may not find it part
                            // of a word, so look at all words and keep the nearest
                            // (forward if possible) in case we don't find an exact one
                            if ( word->t.start > offset ) { // later word in logical order
                                if (nearestForwardSrcIndex != word->src_text_index ||
                                          word->t.start <= nearestForwardSrcOffset ) {
                                    bestBidiRect.top = rc.top + frmline->y;
                                    bestBidiRect.bottom = bestBidiRect.top + frmline->height;
                                    bestBidiRectCtxFlags = ctxFlagsBase;
                                    if ( word_is_rtl ) { // right edge of next logical word, as it is drawn on the left
                                        bestBidiRect.right = word->x + word->width + rc.left + frmline->x;
                                        bestBidiRect.left = bestBidiRect.right - 1;
                                        bestBidiRectCtxFlags |= RECT_CTX_IS_RTL;
                                    }
                                    else { // left edge of next logical word, as it is drawn on the right
                                        bestBidiRect.left = word->x + rc.left + frmline->x;
                                        bestBidiRect.right = bestBidiRect.left + 1;
                                    }
                                    hasBestBidiRect = true;
                                    nearestForwardSrcIndex = word->src_text_index;
                                    nearestForwardSrcOffset = word->t.start;
                                }
                            }
                            else if ( word->t.start+word->t.len <= offset ) { // past word in logical order
                                // Only if/while we haven't yet found one with the right src index and
                                // a forward offset
                                if (nearestForwardSrcIndex != word->src_text_index ||
                                        ( nearestForwardSrcOffset < word->t.start &&
                                          word->t.start+word->t.len > nearestForwardSrcOffset ) ) {
                                    bestBidiRect.top = rc.top + frmline->y;
                                    bestBidiRect.bottom = bestBidiRect.top + frmline->height;
                                    bestBidiRectCtxFlags = ctxFlagsBase;
                                    if ( word_is_rtl ) { // left edge of previous logical word, as it is drawn on the right
                                        bestBidiRect.left = word->x + rc.left + frmline->x;
                                        bestBidiRect.right = bestBidiRect.left + 1;
                                        bestBidiRectCtxFlags |= RECT_CTX_IS_RTL;
                                    }
                                    else { // right edge of previous logical word, as it is drawn on the left
                                        bestBidiRect.right = word->x + word->width + rc.left + frmline->x;
                                        bestBidiRect.left = bestBidiRect.right - 1;
                                    }
                                    hasBestBidiRect = true;
                                    nearestForwardSrcIndex = word->src_text_index;
                                    nearestForwardSrcOffset = word->t.start+word->t.len;
                                }
                            }
                            else { // exact word found
                                // Measure word
                                const src_text_fragment_t * src = txtform->GetSrcInfo(srcIndex);
                                LVFont *font = (LVFont *)src->t.font;
                                lUInt16 w[512];
                                lUInt8 flg[512];
                                lString32 str = src->t.text ? lString32(src->t.text, src->t.len) : lString32();
                                if (offset == word->t.start && str.empty()) {
                                    rect.left = word->x + rc.left + frmline->x;
                                    rect.top = rc.top + frmline->y;
                                    rect.right = rect.left + 1;
                                    rect.bottom = rect.top + frmline->height;
                                    if ( ctxFlags ) {
                                        *ctxFlags |= ctxFlagsBase;
                                        if ( word_is_rtl )
                                            *ctxFlags |= RECT_CTX_IS_RTL;
                                    }
                                    return true;
                                }
                                lUInt32 hints = WORD_FLAGS_TO_FNT_FLAGS(word->flags);
                                font->measureText(
                                    str.c_str()+word->t.start,
                                    word->t.len,
                                    w,
                                    flg,
                                    word->width+50,
                                    '?',
                                    src->lang_cfg,
                                    src->letter_spacing + word->added_letter_spacing,
                                    false,
                                    hints);
                                rect.top = rc.top + frmline->y;
                                rect.bottom = rect.top + frmline->height;
                                // chx is the width of previous chars in the word
                                int chx = (offset > word->t.start) ? w[ offset - word->t.start - 1 ] : 0;
                                if ( word_is_rtl ) {
                                    rect.right = word->x + word->width - chx + rc.left + frmline->x;
                                    rect.left = rect.right - 1;
                                }
                                else {
                                    rect.left = word->x + chx + rc.left + frmline->x;
                                    rect.right = rect.left + 1;
                                }
                                if (extended) { // get width of char at offset
                                    // With one-char-long words, the measured width seems less correct than the one
                                    // measured while making words (noticed with CJK words). Use it instead.
                                    int chw = word->t.len == 1 ? word->width : w[ offset - word->t.start ] - chx;
                                    bool hyphen_added = false;
                                    if ( offset == word->t.start + word->t.len - 1
                                            && (word->flags & LTEXT_WORD_CAN_HYPH_BREAK_LINE_AFTER)
                                            && !src->lang_cfg->hideHyphenationMark() ) {
                                        // if offset is the end of word, and this word has
                                        // been hyphenated, includes the hyphen width
                                        chw += font->getHyphenWidth();
                                        // We then should not account for the right side
                                        // bearing below
                                        hyphen_added = true;
                                    }
                                    if ( word_is_rtl ) {
                                        rect.left = rect.right - chw;
                                        if ( !hyphen_added ) {
                                            // Also remove our added letter spacing for justification
                                            // from the left, to have cleaner highlights.
                                            rect.left += word->added_letter_spacing;
                                        }
                                    }
                                    else {
                                        rect.right = rect.left + chw;
                                        if ( !hyphen_added ) {
                                            // Also remove our added letter spacing for justification
                                            // from the right, to have cleaner highlights.
                                            rect.right -= word->added_letter_spacing;
                                        }
                                    }
                                    if (adjusted) {
                                        // Extend left or right if this glyph overflows its
                                        // origin/advance box (can happen with an italic font,
                                        // or with a regular font on the right of the letter 'f'
                                        // or on the left of the letter 'J').
                                        // Only when negative (overflow) and not when positive
                                        // (which are more frequent), mostly to keep some good
                                        // looking rectangles on the sides when highlighting
                                        // multiple lines.
                                        rect.left += font->getLeftSideBearing(str[offset], true);
                                        if ( !hyphen_added )
                                            rect.right -= font->getRightSideBearing(str[offset], true);
                                        // Should work whether rtl or ltr
                                    }
                                    // Ensure we always return a non-zero width, even for zero-width
                                    // chars or collapsed spaces (to avoid isEmpty() returning true
                                    // which could be considered as a failure)
                                    if ( rect.right <= rect.left ) {
                                        if ( word_is_rtl )
                                            rect.left = rect.right - 1;
                                        else
                                            rect.right = rect.left + 1;
                                    }
                                }
                                if ( ctxFlags ) {
                                    *ctxFlags |= ctxFlagsBase;
                                    if ( word_is_rtl )
                                        *ctxFlags |= RECT_CTX_IS_RTL;
                                }
                                return true;
                            }
                        }
                        if ( lastWord ) {
                            // If no exact word found, return best candidate
                            if (hasBestBidiRect) {
                                rect = bestBidiRect;
                                if ( ctxFlags )
                                    *ctxFlags = bestBidiRectCtxFlags;
                                return true;
                            }
                            // Otherwise, return end of last word (?)
                            rect.top = rc.top + frmline->y;
                            rect.bottom = rect.top + frmline->height;
                            rect.left = word->x + rc.left + frmline->x + word->width;
                            rect.right = rect.left + 1;
                            if ( ctxFlags ) {
                                *ctxFlags |= ctxFlagsBase;
                                if ( word_is_rtl )
                                    *ctxFlags |= RECT_CTX_IS_RTL;
                                // (Not sure if RECT_CTX_IS_RTL should really come
                                // from word_is_rtl and not from para_is_rtl)
                            }
                            return true;
                        }
                    }
                    continue;
                } // end if line_is_bidi

                // ================================
                // Generic code when visual order = logical order
                if ( word->src_text_index>=srcIndex || lastWord ) {
                    // found word from same src line
                    if ( word->flags & (LTEXT_WORD_IS_IMAGE|LTEXT_WORD_IS_INLINE_BOX)
                            || word->src_text_index > srcIndex
                            || (!extended && offset <= word->t.start)
                            || (extended && offset < word->t.start)
                            // if extended, and offset = word->t.start, we want to
                            // measure the first char, which is done in the next else
                            ) {
                        // before this word
                        rect.left = word->x + rc.left + frmline->x;
                        //rect.top = word->y + rc.top + frmline->y + frmline->baseline;
                        rect.top = rc.top + frmline->y;
                        if (extended) {
                            if (word->flags & (LTEXT_WORD_IS_IMAGE|LTEXT_WORD_IS_INLINE_BOX) && word->width > 0)
                                rect.right = rect.left + word->width; // width of image
                            else
                                rect.right = rect.left + 1; // not the right word: no char width
                        }
                        else {
                            rect.right = rect.left + 1;
                        }
                        rect.bottom = rect.top + frmline->height;
                        // No ctxFlags to set
                        return true;
                    } else if ( (word->src_text_index == srcIndex) &&
                                ( (offset < word->t.start+word->t.len) ||
                                  (offset==srcLen && offset == word->t.start+word->t.len) ) ) {
                        // pointer inside this word
                        const src_text_fragment_t * src = txtform->GetSrcInfo(srcIndex);
                        LVFont *font = (LVFont *)src->t.font;
                        lUInt16 w[512];
                        lUInt8 flg[512];
                        lString32 str = src->t.text ? lString32(src->t.text, src->t.len) : lString32();
                        // With "|| (extended && offset < word->t.start)" added to the first if
                        // above, we may now be here with: offset = word->t.start = 0
                        // and a node->getText() returning THE lString32::empty_str:
                        // font->measureText() would segfault on it because its just a dummy
                        // pointer. Not really sure why that happens.
                        // It happens when node is the <a> in:
                        //     <div><span> <a id="someId"/>Anciens </span> <b>...
                        // and offset=0, word->t.start=0, word->t.len=8 .
                        // We can just do as in the first 'if'.
                        if (offset == word->t.start && str.empty()) {
                            rect.left = word->x + rc.left + frmline->x;
                            rect.top = rc.top + frmline->y;
                            rect.right = rect.left + 1;
                            rect.bottom = rect.top + frmline->height;
                            // No ctxFlags to set
                            return true;
                        }
                        lUInt32 hints = WORD_FLAGS_TO_FNT_FLAGS(word->flags);
                        font->measureText(
                            str.c_str()+word->t.start,
                            word->t.len,
                            w,
                            flg,
                            word->width+50,
                            '?',
                            src->lang_cfg,
                            src->letter_spacing + word->added_letter_spacing,
                            false,
                            hints );
                        // chx is the width of previous chars in the word
                        int chx = (offset > word->t.start) ? w[ offset - word->t.start - 1 ] : 0;
                        rect.left = word->x + chx + rc.left + frmline->x;
                        //rect.top = word->y + rc.top + frmline->y + frmline->baseline;
                        rect.top = rc.top + frmline->y;
                        if (extended) { // get width of char at offset
                            // With one-char-long words, the measured width seems less correct than the one
                            // measured while making words (noticed with CJK words). Use it instead.
                            int chw = word->t.len == 1 ? word->width : w[ offset - word->t.start ] - chx;
                            bool hyphen_added = false;
                            if ( offset == word->t.start + word->t.len - 1
                                    && (word->flags & LTEXT_WORD_CAN_HYPH_BREAK_LINE_AFTER)
                                    && !src->lang_cfg->hideHyphenationMark() ) {
                                // if offset is the end of word, and this word has
                                // been hyphenated, includes the hyphen width
                                chw += font->getHyphenWidth();
                                // We then should not account for the right side
                                // bearing below
                                hyphen_added = true;
                            }
                            rect.right = rect.left + chw;
                            if ( !hyphen_added ) {
                                // Also remove our added letter spacing for justification
                                // from the right, to have cleaner highlights.
                                rect.right -= word->added_letter_spacing;
                            }
                            if (adjusted) {
                                // Extend left or right if this glyph overflows its
                                // origin/advance box (can happen with an italic font,
                                // or with a regular font on the right of the letter 'f'
                                // or on the left of the letter 'J').
                                // Only when negative (overflow) and not when positive
                                // (which are more frequent), mostly to keep some good
                                // looking rectangles on the sides when highlighting
                                // multiple lines.
                                rect.left += font->getLeftSideBearing(str[offset], true);
                                if ( !hyphen_added )
                                    rect.right -= font->getRightSideBearing(str[offset], true);
                            }
                            // Ensure we always return a non-zero width, even for zero-width
                            // chars or collapsed spaces (to avoid isEmpty() returning true
                            // which could be considered as a failure)
                            if ( rect.right <= rect.left )
                                rect.right = rect.left + 1;
                        }
                        else
                            rect.right = rect.left + 1;
                        rect.bottom = rect.top + frmline->height;
                        // No ctxFlags to set
                        return true;
                    } else if (lastWord) {
                        // after last word
                        rect.left = word->x + rc.left + frmline->x + word->width;
                        //rect.top = word->y + rc.top + frmline->y + frmline->baseline;
                        rect.top = rc.top + frmline->y;
                        if (extended)
                            rect.right = rect.left + 1; // not the right word: no char width
                        else
                            rect.right = rect.left + 1;
                        rect.bottom = rect.top + frmline->height;
                        // No ctxFlags to set
                        return true;
                    }
                }
            }
            if ( frmline->word_count == 0 && l == txtform->GetLineCount() - 1 && frmline->height == 0 ) {
                // Handle a special case: we may end up setting the last added line a height of
                // zero when we realize no word would be added. We don't want to return the full
                // final node.
                rect.left = rc.left;
                rect.top = rc.top + frmline->y;
                rect.right = rect.left + 1; // not the right word: no char width
                rect.bottom = rect.top + frmline->height + 1;
                // No ctxFlags to set
                return true;
            }
        }
        // return false;
        // Not found, which is possible with a final node with only empty
        // elements. This final node has a rect, so use it.
        rect = rc;
        return true;
    } else {
        // no base final node, using blocks
        //lvRect rc;
        ldomNode * node = getNode();
        int offset = getOffset();
        if ( offset<0 || node->getChildCount()==0 ) {
            node->getAbsRect( rect );
            return true;
            //return rc.topLeft();
        }
        if ( offset < (int)node->getChildCount() ) {
            node->getChildNode(offset)->getAbsRect( rect );
            return true;
            //return rc.topLeft();
        }
        node->getChildNode(node->getChildCount()-1)->getAbsRect( rect );
        return true;
        //return rc.bottomRight();
    }
}
#endif

static bool isBoxingNode(ldomNode * node)
{
    // In the context this is used (xpointers), handle pseudoElems (that don't
    // box anything) just as boxing nodes: ignoring them in XPointers.
    return node->isBoxingNode(true);
}

static bool isTextNode(ldomNode * node)
{
    return (node && node->isText());
}

struct ldomNodeIdPredicate
{
    lUInt16 m_id;
    ldomNodeIdPredicate(lUInt16 id) : m_id(id) {}
    bool operator() (ldomNode * node) {
        return (node && node->getNodeId() == m_id);
    }
};

static bool notNull(ldomNode * node)
{
    return (NULL != node);
}

template<typename T>
static ldomNode * getNodeByIndex(ldomNode *parent, int index, T predicat, int& count)
{
    ldomNode *foundNode = NULL;

    for( int i=0; i < (int)parent->getChildCount(); i++) {
        ldomNode * p = parent->getChildNode(i);
        if( isBoxingNode(p) ) {
            foundNode = getNodeByIndex(p, index, predicat, count);
            if( foundNode )
                return foundNode;
        } else if(predicat(p)) {
            count++;
            if(index == -1 || count == index) {
                if( !foundNode )
                    foundNode = p;
                return foundNode;
            }
        }
    }
    return NULL;
}

/// create XPointer from relative pointer non-normalized string made by toStringV1()
ldomXPointer ldomDocument::createXPointerV1( ldomNode * baseNode, const lString32 & xPointerStr )
{
    //CRLog::trace( "ldomDocument::createXPointer(%s)", UnicodeToUtf8(xPointerStr).c_str() );
    if ( xPointerStr.empty() || !baseNode )
        return ldomXPointer();
    const lChar32 * str = xPointerStr.c_str();
    int index = -1;
    ldomNode * currNode = baseNode;
    lString32 name;
    xpath_step_t step_type;

    while ( *str ) {
        //CRLog::trace( "    %s", UnicodeToUtf8(lString32(str)).c_str() );
        step_type = ParseXPathStep( str, name, index );
        //CRLog::trace( "        name=%s index=%d", UnicodeToUtf8(lString32(name)).c_str(), index );
        switch (step_type ) {
        case xpath_step_error:
            // error
            //CRLog::trace("    xpath_step_error");
            return ldomXPointer();
        case xpath_step_element:
            // element of type 'name' with 'index'        /elemname[N]/
            {
                lUInt16 id = getElementNameIndex( name.c_str() );
                ldomNode * foundItem = currNode->findChildElement(LXML_NS_ANY, id, index > 0 ? index - 1 : -1);
                if (foundItem == NULL && currNode->getChildCount() == 1) {
                    // make saved pointers work properly even after moving of some part of path one element deeper
                    foundItem = currNode->getChildNode(0)->findChildElement(LXML_NS_ANY, id, index > 0 ? index - 1 : -1);
                }
//                int foundCount = 0;
//                for (unsigned i=0; i<currNode->getChildCount(); i++) {
//                    ldomNode * p = currNode->getChildNode(i);
//                    //CRLog::trace( "        node[%d] = %d %s", i, p->getNodeId(), LCSTR(p->getNodeName()) );
//                    if ( p && p->isElement() && p->getNodeId()==id ) {
//                        foundCount++;
//                        if ( foundCount==index || index==-1 ) {
//                            foundItem = p;
//                            break; // DON'T CHECK WHETHER OTHER ELEMENTS EXIST
//                        }
//                    }
//                }
//                if ( foundItem==NULL || (index==-1 && foundCount>1) ) {
//                    //CRLog::trace("    Element %d is not found. foundCount=%d", id, foundCount);
//                    return ldomXPointer(); // node not found
//                }
                if (foundItem == NULL) {
                    //CRLog::trace("    Element %d is not found. foundCount=%d", id, foundCount);
                    return ldomXPointer(); // node not found
                }
                // found element node
                currNode = foundItem;
            }
            break;
        case xpath_step_text:
            // text node with 'index'                     /text()[N]/
            {
                ldomNode * foundItem = NULL;
                int foundCount = 0;
                for (int i=0; i<currNode->getChildCount(); i++) {
                    ldomNode * p = currNode->getChildNode(i);
                    if ( p->isText() ) {
                        foundCount++;
                        if ( foundCount==index || index==-1 ) {
                            foundItem = p;
                        }
                    }
                }
                if ( foundItem==NULL || (index==-1 && foundCount>1) )
                    return ldomXPointer(); // node not found
                // found text node
                currNode = foundItem;
            }
            break;
        case xpath_step_nodeindex:
            // node index                                 /N/
            if ( index<=0 || index>(int)currNode->getChildCount() )
                return ldomXPointer(); // node not found: invalid index
            currNode = currNode->getChildNode( index-1 );
            break;
        case xpath_step_point:
            // point index                                .N
            if (*str)
                return ldomXPointer(); // not at end of string
            if ( currNode->isElement() ) {
                // element point
                if ( index<0 || index>(int)currNode->getChildCount() )
                    return ldomXPointer();
                return ldomXPointer(currNode, index);
            } else {
                // text point
                if ( index<0 || index>(int)currNode->getText().length() )
                    return ldomXPointer();
                return ldomXPointer(currNode, index);
            }
            break;
        }
    }
    return ldomXPointer( currNode, -1 ); // XPath: index==-1
}

/// create XPointer from relative pointer normalized string made by toStringV2()
ldomXPointer ldomDocument::createXPointerV2( ldomNode * baseNode, const lString32 & xPointerStr )
{
    //CRLog::trace( "ldomDocument::createXPointer(%s)", UnicodeToUtf8(xPointerStr).c_str() );
    if ( xPointerStr.empty() || !baseNode )
        return ldomXPointer();
    const lChar32 * str = xPointerStr.c_str();
    int index = -1;
    int count;
    ldomNode * currNode = baseNode;
    ldomNode * foundNode;
    lString32 name;
    xpath_step_t step_type;

    while ( *str ) {
        //CRLog::trace( "    %s", UnicodeToUtf8(lString32(str)).c_str() );
        step_type = ParseXPathStep( str, name, index );
        //CRLog::trace( "        name=%s index=%d", UnicodeToUtf8(lString32(name)).c_str(), index );
        switch (step_type ) {
        case xpath_step_error:
            // error
            //CRLog::trace("    xpath_step_error");
            return ldomXPointer();
        case xpath_step_element:
            // element of type 'name' with 'index'        /elemname[N]/
            {
                ldomNodeIdPredicate predicat(getElementNameIndex( name.c_str() ));
                count = 0;
                foundNode = getNodeByIndex(currNode, index, predicat, count);
                if (foundNode == NULL) {
                    //CRLog::trace("    Element %d is not found. foundCount=%d", id, foundCount);
                    return ldomXPointer(); // node not found
                }
                // found element node
                currNode = foundNode;
                lString32 nm = currNode->getNodeName();
                CRLog::trace("%d -> %s", index, LCSTR(nm));
            }
            break;
        case xpath_step_text:
            //
            count = 0;
            foundNode = getNodeByIndex(currNode, index, isTextNode, count);

            if ( foundNode==NULL )
                return ldomXPointer(); // node not found
            // found text node
            currNode = foundNode;
            break;
        case xpath_step_nodeindex:
            // node index                                 /N/
            count = 0;
            foundNode = getNodeByIndex(currNode, index, notNull, count);
            if ( foundNode == NULL )
                return ldomXPointer(); // node not found: invalid index
            currNode = foundNode;
            break;
        case xpath_step_point:
            // point index                                .N
            if (*str)
                return ldomXPointer(); // not at end of string
            if ( currNode->isElement() ) {
                // element point
                if ( index<0 || index>(int)currNode->getChildCount() )
                    return ldomXPointer();
                return ldomXPointer(currNode, index);
            } else {
                // text point
                if ( index<0 || index>(int)currNode->getText().length() )
                    return ldomXPointer();
                return ldomXPointer(currNode, index);
            }
            break;
        }
    }
    return ldomXPointer( currNode, -1 ); // XPath: index==-1
}

/// returns XPath segment for this element relative to parent element (e.g. "p[10]")
lString32 ldomNode::getXPathSegment()
{
    if ( isNull() || isRoot() )
        return lString32::empty_str;
    ldomNode * parent = getParentNode();
    int cnt = parent->getChildCount();
    int index = 0;
    if ( isElement() ) {
        int id = getNodeId();
        for ( int i=0; i<cnt; i++ ) {
            ldomNode * node = parent->getChildNode(i);
            if ( node == this ) {
                return getNodeName() + "[" + fmt::decimal(index+1) + "]";
            }
            if ( node->isElement() && node->getNodeId()==id )
                index++;
        }
    } else {
        for ( int i=0; i<cnt; i++ ) {
            ldomNode * node = parent->getChildNode(i);
            if ( node == this ) {
                return "text()[" + lString32::itoa(index+1) + "]";
            }
            if ( node->isText() )
                index++;
        }
    }
    return lString32::empty_str;
}

// Using names, old, with boxing elements (non-normalized)
lString32 ldomXPointer::toStringV1()
{
    lString32 path;
    if ( isNull() )
        return path;
    ldomNode * node = getNode();
    int offset = getOffset();
    if ( offset >= 0 ) {
        path << '.' << fmt::decimal(offset);
    }
    ldomNode * p = node;
    ldomNode * mainNode = node->getDocument()->getRootNode();
    while (p && p!=mainNode) {
        ldomNode * parent = p->getParentNode();
        if ( p->isElement() ) {
            // element
            lString32 name = p->getNodeName();
            lUInt16 id = p->getNodeId();
            if ( !parent )
                return "/" + name + path;
            int index = -1;
            int count = 0;
            for ( int i=0; i<parent->getChildCount(); i++ ) {
                ldomNode * node = parent->getChildElementNode( i, id );
                if ( node ) {
                    count++;
                    if ( node==p )
                        index = count;
                }
            }
            if ( count>1 )
                path = cs32("/") + name + "[" + fmt::decimal(index) + "]" + path;
            else
                path = cs32("/") + name + path;
        } else {
            // text
            if ( !parent )
                return cs32("/text()") + path;
            int index = -1;
            int count = 0;
            for ( int i=0; i<parent->getChildCount(); i++ ) {
                ldomNode * node = parent->getChildNode( i );
                if ( node->isText() ) {
                    count++;
                    if ( node==p )
                        index = count;
                }
            }
            if ( count>1 )
                path = cs32("/text()") + "[" + fmt::decimal(index) + "]" + path;
            else
                path = "/text()" + path;
        }
        p = parent;
    }
    return path;
}

template<typename T>
static int getElementIndex(ldomNode* parent, ldomNode *targetNode, T predicat, int& count)
{
    for ( int i=0; i<parent->getChildCount(); i++ ) {
        ldomNode * node = parent->getChildNode( i );
        if( isBoxingNode(node) && targetNode != node ) {
            int index = getElementIndex(node, targetNode, predicat, count);
            if(index > 0)
                return index;
        } else if (predicat(node))
           count++;
        if ( node==targetNode )
            return count;
    }
    return -1;
}

// Using names, new, without boxing elements, so: normalized
lString32 ldomXPointer::toStringV2()
{
    lString32 path;
    if ( isNull() )
        return path;
    ldomNode * node = getNode();
    int offset = getOffset();
    ldomNode * p = node;
    if ( !node->isBoxingNode(true) ) { // (nor pseudoElem)
        if ( offset >= 0 ) {
            path << '.' << fmt::decimal(offset);
        }
    }
    else {
        // Be really sure we get a non boxing node
        if ( offset < p->getChildCount() ) {
            p = p->getChildNode(offset);
            if ( p->isBoxingNode(true) ) {
                p = p->getUnboxedFirstChild();
                if ( !p )
                    p = node->getUnboxedParent();
            }
        }
        else {
            p = p->getUnboxedParent();
        }
    }
    ldomNode * mainNode = node->getDocument()->getRootNode();
    while (p && p!=mainNode) {
        ldomNode * parent = p->getParentNode();
        while( isBoxingNode(parent) )
            parent = parent->getParentNode();
        if ( p->isElement() ) {
            // element
            lString32 name = p->getNodeName();
            if ( !parent )
                return "/" + name + path;
            // The following "cosmetic" xpointer string tweak could be costly
            // in some cases. Do it only when an older dom_version is requested
            // (= previously opened books, as frontend may rely on raw string
            // equality with saved annotations).
            bool explicitFirstIndex = getDocument()->getDOMVersionRequested() >= 20260812;
            int count = 0;
            ldomNodeIdPredicate predicat(p->getNodeId());
            int index = getElementIndex(parent, p, predicat, count);
            if ( !explicitFirstIndex && count == 1 ) {
                // We're first, but see if we have following siblings with the
                // same element name, so we can have "div[1]" instead of "div"
                // when parent has more than one of it (as toStringV1 does).
                ldomNode * n = p;
                while ( (n = n->getUnboxedNextSibling(true)) ) {
                    if ( predicat(n) ) { // We have such a followup sibling
                        count = 2; // there's at least 2 of them
                        break;
                    }
                }
            }
            if ( explicitFirstIndex || count>1 )
                path = cs32("/") + name + "[" + fmt::decimal(index) + "]" + path;
            else
                path = cs32("/") + name + path;
        } else {
            // text
            if ( !parent )
                return cs32("/text()") + path;
            bool explicitFirstIndex = getDocument()->getDOMVersionRequested() >= 20260812;
            int count = 0;
            int index = getElementIndex(parent, p, isTextNode, count);
            if ( !explicitFirstIndex && count == 1 ) {
                // We're first, but see if we have following text siblings,
                // so we can have "text()[1]" instead of "text()" when
                // parent has more than one text node (as toStringV1 does).
                ldomNode * n = p;
                while ( (n = n->getUnboxedNextSibling(false)) ) {
                    if ( isTextNode(n) ) { // We have such a followup sibling
                        count = 2; // there's at least 2 of them
                        break;
                    }
                }
            }
            if ( explicitFirstIndex || count>1 )
                path = cs32("/text()") + "[" + fmt::decimal(index) + "]" + path;
            else
                path = "/text()" + path;
        }
        p = parent;
    }
    return path;
}

// Without element names, normalized (not used)
lString32 ldomXPointer::toStringV2AsIndexes()
{
    lString32 path;
    if ( isNull() )
        return path;
    int offset = getOffset();
    if ( offset >= 0 ) {
        path << "." << fmt::decimal(offset);
    }
    ldomNode * p = getNode();
    ldomNode * rootNode = p->getDocument()->getRootNode();
    while( p && p!=rootNode ) {
        ldomNode * parent = p->getParentNode();
        if ( !parent )
            return "/" + (p->isElement() ? p->getNodeName() : cs32("/text()")) + path;

        while( isBoxingNode(parent) )
            parent = parent->getParentNode();

        int count = 0;
        int index = getElementIndex(parent, p, notNull, count);

        if( index>0 ) {
            path = cs32("/") + fmt::decimal(index) + path;
        } else {
            CRLog::error("!!! child node not found in a parent");
        }
        p = parent;
    }
    return path;
}

// EPUB CFI (Canonical Fragment Identifier)
// https://w3c.github.io/epub-specs/epub33/epubcfi/
//
// A path of steps indexing an element's children: 2, 4, 6... for elements,
// 1, 3, 5... for the text chunks between them (adjacent text nodes make a
// single chunk; comments and PIs take no index). A location inside a chunk
// is a ":charOffset" terminating step. Steps may carry a "[assertion]": we
// only emit element ids.
//
// crengine merges all spine items into one DOM, each wrapped in a <DocFragment>
// (standing for the <html> of a content document), and drops the package
// document (OPF). We therefore assume the usual OPF layout to build the part
// before the "!" indirection step: <spine> as 3rd element child of <package>
// ("/6"), and the Nth <DocFragment> made from the Nth <itemref> ("/(2*(N+1))").

// CFI offsets are offsets into DOM strings, which are UTF-16 encoded
static int getCFITextLength( const lString32 & text )
{
    int length = 0;
    for ( int i=0; i<text.length(); i++ )
        length += text[i] > 0xFFFF ? 2 : 1; // non-BMP chars are a surrogate pair
    return length;
}

// "^" escapes the characters that are special in a CFI
static lString32 escapeCFIAssertion( const lString32 & value )
{
    lString32 escaped;
    escaped.reserve(value.length());
    for ( int i=0; i<value.length(); i++ ) {
        lChar32 c = value[i];
        if ( c=='^' || c=='[' || c==']' || c=='(' || c==')' || c==',' || c==';' || c=='=' )
            escaped << '^';
        escaped << c;
    }
    return escaped;
}

// Makes a "/index" step, with the element id as an assertion when it has one
static lString32 getCFIElementStep( int index, ldomNode * node )
{
    lString32 step;
    step << "/" << fmt::decimal(index);
    if ( node->hasAttribute(attr_id) ) {
        lString32 id = node->getAttributeValue(attr_id);
        // ldomDocumentFragmentWriter prefixed it with "_doc_fragment_N_ " to keep
        // ids unique across the merged sub-documents: recover the original.
        if ( id.startsWith(U"_doc_fragment_") )
            id = id.substr(id.pos(lString32(" ")) + 1);
        if ( !id.empty() )
            step << "[" << escapeCFIAssertion(id) << "]";
    }
    return step;
}

struct cfiChildScanState {
    ldomNode * target;
    int elementCount; // nb of element children before target
    int textLength;   // length of the text chunk right before target
    bool found;
    cfiChildScanState( ldomNode * node ) : target(node), elementCount(0), textLength(0), found(false) { }
};

// Walks the children of parent (boxing elements being transparent, as they
// don't exist in the source document) to index target as a CFI step.
static void scanCFIChildren( ldomNode * parent, cfiChildScanState & scan )
{
    int count = parent->getChildCount();
    for ( int i=0; i<count; i++ ) {
        ldomNode * child = parent->getChildNode(i);
        if ( child == scan.target ) {
            scan.found = true;
            return;
        }
        if ( child->isBoxingNode() ) { // autoBoxing, floatBox, inlineBox, tabularBox
            scanCFIChildren(child, scan);
            if ( scan.found )
                return;
        }
        else if ( child->isBoxingNode(true) ) {
            continue; // pseudoElem: generated content, not in the source document
        }
        else if ( child->isElement() ) {
            scan.elementCount++;
            scan.textLength = 0; // this element ends any preceding text chunk
        }
        else if ( child->isText() ) {
            scan.textLength += getCFITextLength(child->getText());
        }
    }
}

// Builds the CFI steps for the pointed location, from the package document down
// to the target. The indirection step ("!") is glued to the step it introduces,
// as a path may neither start nor end on it.
// Returns false if the location can't be expressed as a CFI.
static bool getCFIPathSteps( const ldomXPointer & pointer, lString32Collection & steps )
{
    steps.clear();
    if ( pointer.isNull() )
        return false;
    ldomNode * node = pointer.getNode();
    int offset = pointer.getOffset();
    ldomNode * p = node;
    if ( node->isBoxingNode(true) ) { // (or pseudoElem)
        // Get a node that exists in the source document (as toStringV2() does)
        if ( offset >= 0 && offset < p->getChildCount() ) {
            p = p->getChildNode(offset);
            if ( p->isBoxingNode(true) ) {
                p = p->getUnboxedFirstChild();
                if ( !p )
                    p = node->getUnboxedParent();
            }
        }
        else {
            p = node->getUnboxedParent();
        }
        offset = -1;
    }
    else if ( p->isElement() && offset >= 0 ) {
        // An offset on an element indexes its children, which a CFI can't
        // express: point at the start of that child instead.
        ldomNode * child = offset < p->getChildCount() ? p->getChildNode(offset) : NULL;
        while ( child && child->isBoxingNode(true) )
            child = child->getUnboxedFirstChild();
        if ( child ) {
            p = child;
            offset = p->isText() ? 0 : -1;
        }
        else { // no such child: point at the element
            offset = -1;
        }
    }
    if ( !p )
        return false;

    lString32Collection reversed; // steps are gathered from the target upwards
    ldomNode * docFragment = NULL;
    ldomNode * rootNode = node->getDocument()->getRootNode();
    while ( p && p != rootNode ) {
        if ( p->getNodeId() == el_DocFragment ) {
            // The pointer targets a whole content document: point at its <body>
            docFragment = p;
            if ( reversed.length() == 0 ) {
                ldomNode * body = NULL;
                for ( int i=0; i<p->getChildCount() && !body; i++ ) {
                    ldomNode * child = p->getChildNode(i);
                    if ( child->isElement() && child->getNodeId() == el_body )
                        body = child;
                }
                reversed.add( body ? getCFIElementStep(4, body) : cs32("/4") );
            }
            break;
        }
        ldomNode * parent = p->getParentNode();
        while ( parent && isBoxingNode(parent) )
            parent = parent->getParentNode();
        if ( !parent )
            break;
        if ( parent->getNodeId() == el_DocFragment ) {
            // Only <body> has a counterpart in the source document (the other
            // possible child, <stylesheet>, is a crengine internal element).
            if ( p->getNodeId() != el_body )
                return false;
            reversed.add( getCFIElementStep(4, p) );
            docFragment = parent;
            break;
        }
        if ( parent == rootNode )
            break; // root element: makes no CFI step
        cfiChildScanState scan(p);
        scanCFIChildren(parent, scan);
        if ( !scan.found )
            return false;
        if ( p->isElement() ) {
            reversed.add( getCFIElementStep(2*(scan.elementCount+1), p) );
        }
        else { // text node, which can only be the node we started from
            lString32 step;
            step << "/" << fmt::decimal(2*scan.elementCount + 1);
            if ( offset >= 0 ) {
                // Offsets are relative to the whole text chunk
                lString32 text = p->getText();
                int o = offset <= text.length() ? offset : text.length();
                step << ":" << fmt::decimal(scan.textLength + getCFITextLength(text.substr(0, o)));
            }
            reversed.add( step );
        }
        p = parent;
    }

    if ( docFragment ) {
        // Index of the <itemref> in the spine this <DocFragment> was made from
        int index = 0;
        ldomNode * parent = docFragment->getParentNode();
        if ( parent ) {
            for ( int i=0; i<parent->getChildCount(); i++ ) {
                ldomNode * sibling = parent->getChildNode(i);
                if ( sibling == docFragment )
                    break;
                if ( sibling->getNodeId() == el_DocFragment )
                    index++;
            }
        }

        // because the OPF DOM is discarded we derive the cfi root by convention
        steps.add( cs32("/6") );
        steps.add( cs32("/") + fmt::decimal(2*(index+1)) );
        // The <body> step, gathered last, is the one reached through the indirection
        reversed[reversed.length()-1] = cs32("!") + reversed[reversed.length()-1];
    }
    for ( int i=reversed.length()-1; i>=0; i-- )
        steps.add( reversed[i] );
    return steps.length() > 0;
}

lString32 ldomEPubCFI::toString()
{
    lString32Collection steps;
    if ( !getCFIPathSteps(_pointer, steps) )
        return lString32::empty_str;
    lString32 cfi;
    for ( int i=0; i<steps.length(); i++ )
        cfi << steps[i];
    return cs32("epubcfi(") + cfi + ")";
}

lString32 ldomEPubCFI::toRangeString( const ldomXPointer & to )
{
    if ( _pointer.isNull() || to.isNull() )
        return lString32::empty_str;
    if ( _pointer.getNode()->getDocument() != to.getNode()->getDocument() )
        return lString32::empty_str;
    // A range is expressed in document order
    ldomXPointer start = _pointer;
    ldomXPointer end = to;
    if ( ldomXPointerEx(start).compare( ldomXPointerEx(end) ) > 0 ) {
        start = to;
        end = _pointer;
    }
    lString32Collection startSteps;
    lString32Collection endSteps;
    if ( !getCFIPathSteps(start, startSteps) || !getCFIPathSteps(end, endSteps) )
        return lString32::empty_str;

    // The parent path takes the deepest common path. It must not be empty, and
    // neither may the end subpath; the start subpath may, when the end location
    // lies within the subtree rooted at the start location.
    int limit = endSteps.length() - 1;
    if ( limit > startSteps.length() )
        limit = startSteps.length();
    int common = 0;
    while ( common < limit && startSteps[common] == endSteps[common] )
        common++;
    if ( common == 0 )
        return lString32::empty_str; // no common parent path: no range

    lString32 cfi;
    for ( int i=0; i<common; i++ )
        cfi << startSteps[i];
    cfi << ",";
    for ( int i=common; i<startSteps.length(); i++ )
        cfi << startSteps[i];
    cfi << ",";
    for ( int i=common; i<endSteps.length(); i++ )
        cfi << endSteps[i];
    return cs32("epubcfi(") + cfi + ")";
}

#if BUILD_LITE!=1
int ldomDocument::getFullHeight()
{
    RenderRectAccessor rd( this->getRootNode() );
    return rd.getHeight() + rd.getY();
}
#endif




lString32 extractDocAuthors( ldomDocument * doc, lString32 delimiter, bool shortMiddleName )
{
    if ( delimiter.empty() )
        delimiter = ", ";
    lString32 authors;
    for ( int i=0; i<16; i++) {
        lString32 path = cs32("/FictionBook/description/title-info/author[") + fmt::decimal(i+1) + "]";
        ldomXPointer pauthor = doc->createXPointer(path);
        if ( !pauthor ) {
            //CRLog::trace( "xpath not found: %s", UnicodeToUtf8(path).c_str() );
            break;
        }
        lString32 firstName = pauthor.relative( U"/first-name" ).getText().trim();
        lString32 lastName = pauthor.relative( U"/last-name" ).getText().trim();
        lString32 middleName = pauthor.relative( U"/middle-name" ).getText().trim();
        lString32 author = firstName;
        if ( !author.empty() )
            author += " ";
        if ( !middleName.empty() )
            author += shortMiddleName ? lString32(middleName, 0, 1) + "." : middleName;
        if ( !lastName.empty() && !author.empty() )
            author += " ";
        author += lastName;
        if ( !authors.empty() )
            authors += delimiter;
        authors += author;
    }
    return authors;
}

lString32 extractDocTitle( ldomDocument * doc )
{
    return doc->createXPointer(U"/FictionBook/description/title-info/book-title").getText().trim();
}

lString32 extractDocLanguage( ldomDocument * doc )
{
    return doc->createXPointer(U"/FictionBook/description/title-info/lang").getText().trim();
}

lString32 extractDocSeries( ldomDocument * doc, int * pSeriesNumber )
{
    lString32 res;
    ldomNode * series = doc->createXPointer(U"/FictionBook/description/title-info/sequence").getNode();
    if ( series ) {
        lString32 sname = lString32(series->getAttributeValue(attr_name)).trim();
        lString32 snumber = series->getAttributeValue(attr_number);
        if ( !sname.empty() ) {
            if ( pSeriesNumber ) {
                *pSeriesNumber = snumber.atoi();
                res = sname;
            } else {
                res << "(" << sname;
                if ( !snumber.empty() )
                    res << " #" << snumber << ")";
            }
        }
    }
    return res;
}

lString32 extractDocSeriesAndNumber( ldomDocument * doc, lString32 & seriesNumber )
{
    lString32 seriesName;
    seriesNumber.clear();
    // There might be multiple <sequence>, this handles only the first one
    ldomNode * series = doc->createXPointer(U"/FictionBook/description/title-info/sequence").getNode();
    if ( series ) {
        seriesName = series->getAttributeValue(attr_name);
        PreProcessXmlString(seriesName, 0);
        seriesName.trim();
        seriesNumber = series->getAttributeValue(attr_number);
        PreProcessXmlString(seriesNumber, 0);
        seriesNumber.trim();
    }
    return seriesName;
}

lString32 extractDocKeywords( ldomDocument * doc )
{
    lString32 res;
    // Year
    res << doc->createXPointer(U"/FictionBook/description/title-info/date").getText().trim();
    // Genres
    for ( int i=0; i<16; i++) {
        lString32 path = cs32("/FictionBook/description/title-info/genre[") + fmt::decimal(i+1) + "]";
        ldomXPointer genre = doc->createXPointer(path);
        if ( !genre ) {
            break;
        }
        lString32 text = genre.getText().trim();
        if (!text.empty()) {
            if (!res.empty())
                res << "\n";
            res << text;
        }
    }
    return res;
}

lString32 extractDocDescription( ldomDocument * doc )
{
    // We put all other FB2 meta info in this description
    lString32 res;

    // Annotation (description)
    res << doc->createXPointer(U"/FictionBook/description/title-info/annotation").getText().trim();

    // Translators
    lString32 translators;
    int nbTranslators = 0;
    for ( int i=0; i<16; i++) {
        lString32 path = cs32("/FictionBook/description/title-info/translator[") + fmt::decimal(i+1) + "]";
        ldomXPointer ptranslator = doc->createXPointer(path);
        if ( !ptranslator ) {
            break;
        }
        lString32 firstName = ptranslator.relative( U"/first-name" ).getText().trim();
        lString32 lastName = ptranslator.relative( U"/last-name" ).getText().trim();
        lString32 middleName = ptranslator.relative( U"/middle-name" ).getText().trim();
        lString32 translator = firstName;
        if ( !translator.empty() )
            translator += " ";
        if ( !middleName.empty() )
            translator += middleName;
        if ( !lastName.empty() && !translator.empty() )
            translator += " ";
        translator += lastName;
        if ( !translators.empty() )
            translators << "\n";
        translators << translator;
        nbTranslators++;
    }
    if ( !translators.empty() ) {
        if ( !res.empty() )
            res << "\n\n";
        if ( nbTranslators > 1 )
            res << "Translators:\n" << translators;
        else
            res << "Translator: " << translators;
    }

    // Publication info & publisher
    ldomXPointer publishInfo = doc->createXPointer(U"/FictionBook/description/publish-info");
    if ( !publishInfo.isNull() ) {
        lString32 publisher = publishInfo.relative( U"/publisher" ).getText().trim();
        lString32 pubcity = publishInfo.relative( U"/city" ).getText().trim();
        lString32 pubyear = publishInfo.relative( U"/year" ).getText().trim();
        lString32 isbn = publishInfo.relative( U"/isbn" ).getText().trim();
        lString32 bookName = publishInfo.relative( U"/book-name" ).getText().trim();
        lString32 publication;
        if ( !publisher.empty() || !pubcity.empty() ) {
            if ( !publisher.empty() ) {
                publication << publisher;
            }
            if ( !pubcity.empty() ) {
                if ( !!publisher.empty() ) {
                    publication << ", ";
                }
                publication << pubcity;
            }
        }
        if ( !pubyear.empty() || !isbn.empty() ) {
            if ( !publication.empty() )
                publication << "\n";
            if ( !pubyear.empty() ) {
                publication << pubyear;
            }
            if ( !isbn.empty() ) {
                if ( !pubyear.empty() ) {
                    publication << ", ";
                }
                publication << isbn;
            }
        }
        if ( !bookName.empty() ) {
            if ( !publication.empty() )
                publication << "\n";
            publication << bookName;
        }
        if ( !publication.empty() ) {
            if ( !res.empty() )
                res << "\n\n";
            res << "Publication:\n" << publication;
        }
    }

    // Document info
    ldomXPointer pDocInfo = doc->createXPointer(U"/FictionBook/description/document-info");
    if ( !pDocInfo.isNull() ) {
        lString32 docInfo;
        lString32 docAuthors;
        int nbAuthors = 0;
        for ( int i=0; i<16; i++) {
            lString32 path = cs32("/FictionBook/description/document-info/author[") + fmt::decimal(i+1) + "]";
            ldomXPointer pdocAuthor = doc->createXPointer(path);
            if ( !pdocAuthor ) {
                break;
            }
            lString32 firstName = pdocAuthor.relative( U"/first-name" ).getText().trim();
            lString32 lastName = pdocAuthor.relative( U"/last-name" ).getText().trim();
            lString32 middleName = pdocAuthor.relative( U"/middle-name" ).getText().trim();
            lString32 docAuthor = firstName;
            if ( !docAuthor.empty() )
                docAuthor += " ";
            if ( !middleName.empty() )
                docAuthor += middleName;
            if ( !lastName.empty() && !docAuthor.empty() )
                docAuthor += " ";
            docAuthor += lastName;
            if ( !docAuthors.empty() )
                docAuthors << "\n";
            docAuthors << docAuthor;
            nbAuthors++;
        }
        if ( !docAuthors.empty() ) {
            if ( nbAuthors > 1 )
                docInfo << "Authors:\n" << docAuthors;
            else
                docInfo << "Author: " << docAuthors;
        }
        lString32 docPublisher = pDocInfo.relative( U"/publisher" ).getText().trim();
        lString32 docId = pDocInfo.relative( U"/id" ).getText().trim();
        lString32 docVersion = pDocInfo.relative( U"/version" ).getText().trim();
        lString32 docDate = pDocInfo.relative( U"/date" ).getText().trim();
        lString32 docHistory = pDocInfo.relative( U"/history" ).getText().trim();
        lString32 docSrcUrl = pDocInfo.relative( U"/src-url" ).getText().trim();
        lString32 docSrcOcr = pDocInfo.relative( U"/src-ocr" ).getText().trim();
        lString32 docProgramUsed = pDocInfo.relative( U"/program-used" ).getText().trim();
        if ( !docPublisher.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "Publisher: " << docPublisher;
        }
        if ( !docId.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "Id: " << docId;
        }
        if ( !docVersion.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "Version: " << docVersion;
        }
        if ( !docDate.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "Date: " << docDate;
        }
        if ( !docHistory.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "History: " << docHistory;
        }
        if ( !docSrcUrl.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "URL: " << docSrcUrl;
        }
        if ( !docSrcOcr.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "OCR: " << docSrcOcr;
        }
        if ( !docProgramUsed.empty() ) {
            if ( !docInfo.empty() )
                docInfo << "\n";
            docInfo << "Application: " << docProgramUsed;
        }
        if ( !docInfo.empty() ) {
            if ( !res.empty() )
                res << "\n\n";
            res << "Document:\n" << docInfo;
        }
    }

    return res;
}

void ldomXPointerEx::initIndex()
{
    int m[MAX_DOM_LEVEL];
    ldomNode * p = getNode();
    _level = 0;
    while ( p ) {
        m[_level] = p->getNodeIndex();
        _level++;
        if ( _level == MAX_DOM_LEVEL ) {
            getDocument()->printWarning("ldomXPointerEx level overflow (too many nested nodes)", 1);
            break;
        }
        p = p->getParentNode();
    }
    for ( int i=0; i<_level; i++ ) {
        _indexes[ i ] = m[ _level - i - 1 ];
    }
}

bool ldomXPointerEx::isPathPrefixOf( const ldomXPointerEx & v ) const
{
    if ( _level > v._level )
        return false;
    for ( int i=0; i<_level; i++ ) {
        if ( _indexes[i] != v._indexes[i] )
            return false;
    }
    return true;
}

/// move to sibling #
bool ldomXPointerEx::sibling( int index )
{
    if ( _level <= 1 )
        return false;
    ldomNode * p = getNode()->getParentNode();
    if ( !p || index < 0 || index >= (int)p->getChildCount() )
        return false;
    setNode( p->getChildNode( index ) );
    setOffset(0);
    _indexes[ _level-1 ] = index;
    return true;
}

/// move to next sibling
bool ldomXPointerEx::nextSibling()
{
    if ( _level <= 1 )
        return false;
    return sibling( _indexes[_level-1] + 1 );
}

/// move to previous sibling
bool ldomXPointerEx::prevSibling()
{
    if ( _level <= 1 )
        return false;
    return sibling( _indexes[_level-1] - 1 );
}

/// move to next sibling element
bool ldomXPointerEx::nextSiblingElement()
{
    if ( _level <= 1 )
        return false;
    ldomNode * node = getNode();
    ldomNode * p = node->getParentNode();
    for ( int i=_indexes[_level-1] + 1; i<(int)p->getChildCount(); i++ ) {
        if ( p->getChildNode( i )->isElement() )
            return sibling( i );
    }
    return false;
}

/// move to previous sibling element
bool ldomXPointerEx::prevSiblingElement()
{
    if ( _level <= 1 )
        return false;
    ldomNode * node = getNode();
    ldomNode * p = node->getParentNode();
    for ( int i=_indexes[_level-1] - 1; i>=0; i-- ) {
        if ( p->getChildNode( i )->isElement() )
            return sibling( i );
    }
    return false;
}

/// move to next sibling or parent's next sibling
bool ldomXPointerEx::nextOuterElement()
{
    if ( !ensureElement() )
        return false;
    for (;;) {
        if ( nextSiblingElement() )
            return true;
        if ( !parent() )
            return false;
    }
}

/// move to (end of) last and deepest child node descendant of current node
bool ldomXPointerEx::lastInnerNode(bool toTextEnd)
{
    if ( !getNode() )
        return false;
    while ( lastChild() ) {}
    if ( isText() && toTextEnd ) {
        setOffset(getNode()->getText().length());
    }
    return true;
}

/// move to (end of) last and deepest child text node descendant of current node
bool ldomXPointerEx::lastInnerTextNode(bool toTextEnd)
{
    if ( !getNode() )
        return false;
    if ( isText() ) {
        if (toTextEnd)
            setOffset(getNode()->getText().length());
        return true;
    }
    if ( lastChild() ) {
        do {
            if (lastInnerTextNode(toTextEnd))
                return true;
        } while ( prevSibling() );
        parent();
    }
    return false;

}

/// move to parent
bool ldomXPointerEx::parent()
{
    if ( _level<=1 )
        return false;
    setNode( getNode()->getParentNode() );
    setOffset(0);
    _level--;
    return true;
}

/// move to child #
bool ldomXPointerEx::child( int index )
{
    if ( _level >= MAX_DOM_LEVEL )
        return false;
    int count = getNode()->getChildCount();
    if ( index<0 || index>=count )
        return false;
    _indexes[ _level++ ] = index;
    setNode( getNode()->getChildNode( index ) );
    setOffset(0);
    return true;
}

/// compare two pointers, returns -1, 0, +1
int ldomXPointerEx::compare( const ldomXPointerEx& v ) const
{
    int i;
    for ( i=0; i<_level && i<v._level; i++ ) {
        if ( _indexes[i] < v._indexes[i] )
            return -1;
        if ( _indexes[i] > v._indexes[i] )
            return 1;
    }
    if ( _level < v._level ) {
        return -1;
//        if ( getOffset() < v._indexes[i] )
//            return -1;
//        if ( getOffset() > v._indexes[i] )
//            return 1;
//        return -1;
    }
    if ( _level > v._level ) {
        if ( _indexes[i] < v.getOffset() )
            return -1;
        if ( _indexes[i] > v.getOffset() )
            return 1;
        return 1;
    }
    if ( getOffset() < v.getOffset() )
        return -1;
    if ( getOffset() > v.getOffset() )
        return 1;
    return 0;
}

/// calls specified function recursively for all elements of DOM tree
void ldomXPointerEx::recurseElements( void (*pFun)( ldomXPointerEx & node ) )
{
    if ( !isElement() )
        return;
    pFun( *this );
    if ( child( 0 ) ) {
        do {
            recurseElements( pFun );
        } while ( nextSibling() );
        parent();
    }
}

/// calls specified function recursively for all nodes of DOM tree
void ldomXPointerEx::recurseNodes( void (*pFun)( ldomXPointerEx & node ) )
{
    if ( !isElement() )
        return;
    pFun( *this );
    if ( child( 0 ) ) {
        do {
            recurseElements( pFun );
        } while ( nextSibling() );
        parent();
    }
}

/// returns true if this interval intersects specified interval
bool ldomXRange::checkIntersection( ldomXRange & v )
{
    if ( isNull() || v.isNull() )
        return false;
    if ( _end.compare( v._start ) < 0 )
        return false;
    if ( _start.compare( v._end ) > 0 )
        return false;
    return true;
}

/// create list by filtering existing list, to get only values which intersect filter range
ldomXRangeList::ldomXRangeList( ldomXRangeList & srcList, ldomXRange & filter )
{
    for ( int i=0; i<srcList.length(); i++ ) {
        if ( srcList[i]->checkIntersection( filter ) )
            LVPtrVector<ldomXRange>::add( new ldomXRange( *srcList[i] ) );
    }
}

/// copy constructor of full node range
ldomXRange::ldomXRange( ldomNode * p, bool fitEndToLastInnerChild )
: _start( p, 0 ), _end( p, p->isText() ? p->getText().length() : p->getChildCount() ), _flags(1)
{
    // Note: the above initialization seems wrong: for a non-text
    // node, offset seems of no-use, and setting it to the number
    // of children wouldn't matter (and if the original aim was to
    // extend end to include the last child, the range would ignore
    // this last child descendants).
    // The following change might well be the right behaviour expected
    // from ldomXRange(ldomNode) and fixing a bug, but let's keep
    // this "fixed" behaviour an option
    if (fitEndToLastInnerChild && !p->isText()) {
        // Update _end to point to the last deepest inner child node,
        // and to the end of its text if it is a text npde.
        ldomXPointerEx tmp = _start;
        if (tmp.lastInnerNode(true)) {
            _end = tmp;
        }
    }
    // Note: code that walks or compare a ldomXRange may include or
    // exclude the _end: most often, it's excluded.
    // If it is a text node, the end points to text.length(), so after the
    // last char, and it then includes the last char.
    // If it is a non-text node, we could choose to include or exclude it
    // in XPointers comparisons. Including it would have the node included,
    // but not its children (because a child is after its parent in
    // comparisons), which feels strange.
    // So, excluding it looks like the sanest choice.
    // But then, with fitEndToLastInnerChild, if that last inner child
    // is a <IMG> node, it will be the _end, but won't then be included
    // in the range... The proper way to include it then would be to use
    // ldomXPointerEx::nextOuterElement(), but this is just a trick (it
    // would fail if that node is the last in the document, and
    // getNearestParent() would move up unnecessary ancestors...)
    // So, better check the functions that we use to see how they would
    // cope with that case.
}

static const ldomXPointerEx & _max( const ldomXPointerEx & v1,  const ldomXPointerEx & v2 )
{
    int c = v1.compare( v2 );
    if ( c>=0 )
        return v1;
    else
        return v2;
}

static const ldomXPointerEx & _min( const ldomXPointerEx & v1,  const ldomXPointerEx & v2 )
{
    int c = v1.compare( v2 );
    if ( c<=0 )
        return v1;
    else
        return v2;
}

/// create intersection of two ranges
ldomXRange::ldomXRange( const ldomXRange & v1,  const ldomXRange & v2 )
    : _start( _max( v1._start, v2._start ) ), _end( _min( v1._end, v2._end ) )
{
}

/// create list splittiny existing list into non-overlapping ranges
ldomXRangeList::ldomXRangeList( ldomXRangeList & srcList, bool splitIntersections )
{
    if ( srcList.empty() )
        return;
    int i;
    if ( splitIntersections ) {
        ldomXRange * maxRange = new ldomXRange( *srcList[0] );
        for ( i=1; i<srcList.length(); i++ ) {
            if ( srcList[i]->getStart().compare( maxRange->getStart() ) < 0 )
                maxRange->setStart( srcList[i]->getStart() );
            if ( srcList[i]->getEnd().compare( maxRange->getEnd() ) > 0 )
                maxRange->setEnd( srcList[i]->getEnd() );
        }
        maxRange->setFlags(0);
        add( maxRange );
        for ( i=0; i<srcList.length(); i++ )
            split( srcList[i] );
        for ( int i=length()-1; i>=0; i-- ) {
            if ( get(i)->getFlags()==0 )
                erase( i, 1 );
        }
    } else {
        for ( i=0; i<srcList.length(); i++ )
            add( new ldomXRange( *srcList[i] ) );
    }
}

/// split into subranges using intersection
void ldomXRangeList::split( ldomXRange * r )
{
    int i;
    for ( i=0; i<length(); i++ ) {
        if ( r->checkIntersection( *get(i) ) ) {
            ldomXRange * src = remove( i );
            int cmp1 = src->getStart().compare( r->getStart() );
            int cmp2 = src->getEnd().compare( r->getEnd() );
            //TODO: add intersections
            if ( cmp1 < 0 && cmp2 < 0 ) {
                //   0====== src ======0
                //        X======= r=========X
                //   1111122222222222222
                ldomXRange * r1 = new ldomXRange( src->getStart(), r->getStart(), src->getFlags() );
                ldomXRange * r2 = new ldomXRange( r->getStart(), src->getEnd(), src->getFlags() | r->getFlags() );
                insert( i++, r1 );
                insert( i, r2 );
                delete src;
            } else if ( cmp1 > 0 && cmp2 > 0 ) {
                //           0====== src ======0
                //     X======= r=========X
                //           2222222222222233333
                ldomXRange * r2 = new ldomXRange( src->getStart(), r->getEnd(), src->getFlags() | r->getFlags() );
                ldomXRange * r3 = new ldomXRange( r->getEnd(), src->getEnd(), src->getFlags() );
                insert( i++, r2 );
                insert( i, r3 );
                delete src;
            } else if ( cmp1 < 0 && cmp2 > 0 ) {
                // 0====== src ================0
                //     X======= r=========X
                ldomXRange * r1 = new ldomXRange( src->getStart(), r->getStart(), src->getFlags() );
                ldomXRange * r2 = new ldomXRange( r->getStart(), r->getEnd(), src->getFlags() | r->getFlags() );
                ldomXRange * r3 = new ldomXRange( r->getEnd(), src->getEnd(), src->getFlags() );
                insert( i++, r1 );
                insert( i++, r2 );
                insert( i, r3 );
                delete src;
            } else if ( cmp1 == 0 && cmp2 > 0 ) {
                //   0====== src ========0
                //   X====== r=====X
                ldomXRange * r1 = new ldomXRange( src->getStart(), r->getEnd(), src->getFlags() | r->getFlags() );
                ldomXRange * r2 = new ldomXRange( r->getEnd(), src->getEnd(), src->getFlags() );
                insert( i++, r1 );
                insert( i, r2 );
                delete src;
            } else if ( cmp1 < 0 && cmp2 == 0 ) {
                //   0====== src =====0
                //      X====== r=====X
                ldomXRange * r1 = new ldomXRange( src->getStart(), r->getStart(), src->getFlags() );
                ldomXRange * r2 = new ldomXRange( r->getStart(), r->getEnd(), src->getFlags() | r->getFlags() );
                insert( i++, r1 );
                insert( i, r2 );
                delete src;
            } else {
                //        0====== src =====0
                //   X============== r===========X
                //
                //        0====== src =====0
                //   X============== r=====X
                //
                //   0====== src =====0
                //   X============== r=====X
                //
                //   0====== src ========0
                //   X========== r=======X
                src->setFlags( src->getFlags() | r->getFlags() );
                insert( i, src );
            }
        }
    }
}

#if BUILD_LITE!=1

bool ldomDocument::findText( lString32 pattern, bool caseInsensitive, bool reverse, int minY, int maxY, ldomXRangeList & ranges, int maxCount, int maxHeight, int maxHeightCheckStartY, bool patternIsRegex, lUInt32 searchFlags, bool maxHeightCheckStartOnExistingMatch )
{
    if ( minY<0 )
        minY = 0;
    int fh = getFullHeight();
    if ( maxY<=0 || maxY>fh )
        maxY = fh;
    // ldomXPointer start = createXPointer( lvPoint(0, minY), reverse?-1:1 );
    // ldomXPointer end = createXPointer( lvPoint(10000, maxY), reverse?-1:1 );
    // If we're provided with minY or maxY in some empty space (margins, empty
    // elements...), they may not resolve to a XPointer.
    // Find a valid y near each of them that does resolve to a XPointer:
    // We also want to get start/end point to logical-order HTML nodes,
    // which might be different from visual-order in bidi text.
    ldomXPointer start;
    ldomXPointer end;
    for (int y = minY; y >= 0; y--) {
        start = createXPointer( lvPoint(0, y), reverse ? PT_DIR_SCAN_BACKWARD_LOGICAL_FIRST
                                                       : PT_DIR_SCAN_FORWARD_LOGICAL_FIRST );
        if (!start.isNull())
            break;
    }
    if (start.isNull()) {
        // If none found (can happen when minY=0 and blank content at start
        // of document like a <br/>), scan forward from document start
        for (int y = 0; y <= fh; y++) {
            start = createXPointer( lvPoint(0, y), reverse ? PT_DIR_SCAN_BACKWARD_LOGICAL_FIRST
                                                           : PT_DIR_SCAN_FORWARD_LOGICAL_FIRST );
            if (!start.isNull())
                break;
        }
    }
    for (int y = maxY; y <= fh; y++) {
        end = createXPointer( lvPoint(10000, y), reverse ? PT_DIR_SCAN_BACKWARD_LOGICAL_LAST
                                                         : PT_DIR_SCAN_FORWARD_LOGICAL_LAST );
        if (!end.isNull())
            break;
    }
    if (end.isNull()) {
        // If none found (can happen when maxY=fh and blank content at end
        // of book like a <br/>), scan backward from document end
        for (int y = fh; y >= 0; y--) {
            end = createXPointer( lvPoint(10000, y), reverse ? PT_DIR_SCAN_BACKWARD_LOGICAL_LAST
                                                             : PT_DIR_SCAN_FORWARD_LOGICAL_LAST );
            if (!end.isNull())
                break;
        }
    }

    if ( start.isNull() || end.isNull() )
        return false;
    ldomXRange range( start, end );
    CRLog::debug("ldomDocument::findText() for Y %d..%d, range %d..%d",
                 minY, maxY, start.toPoint().y, end.toPoint().y);
    if ( range.getStart().toPoint().y==-1 ) {
        range.getStart().nextVisibleText();
        CRLog::debug("ldomDocument::findText() updated range %d..%d",
                     range.getStart().toPoint().y, range.getEnd().toPoint().y);
    }
    if ( range.getEnd().toPoint().y==-1 ) {
        range.getEnd().prevVisibleText();
        CRLog::debug("ldomDocument::findText() updated range %d..%d",
                     range.getStart().toPoint().y, range.getEnd().toPoint().y);
    }
    if ( range.isNull() ) {
        CRLog::debug("No text found: Range is empty");
        return false;
    }
    return range.findText( pattern, caseInsensitive, reverse, ranges, maxCount, maxHeight, maxHeightCheckStartY, false, patternIsRegex, searchFlags, maxHeightCheckStartOnExistingMatch );
}

#if USE_SRELL_REGEX ==1

#define REGEX_UNDEFINED_ERROR  -2
#define REGEX_NOT_FOUND        -1
#define REGEX_FOUND             0
#define REGEX_FOUND_SOFT_HYPHEN 1
#define REGEX_TOO_COMPLEX       srell::regex_constants::error_complexity
#define REGEX_IS_EVIL         666

static inline void lowercasePattern(lString32 & pattern)
{
    lChar32 * pattern_str = pattern.modify();
    for (int i = 0; i < pattern.length(); ++i) {
        if (pattern[i] == U'\\') {
            ++i; // skip next character e.g. `\W`, `\w`
            continue;
        }
        lStr_lowercase( pattern_str+i, 1 );
    }
}

// error set if regex_search throws an error
static int regexSearchError = 0;

// get and clear regexSearchError
int getAndClearRegexSearchError()
{
    int retval = regexSearchError;
    regexSearchError = 0;
    return retval;
}

/* test for some kown evil regex (exponential time)
 * see https://en.wikipedia.org/wiki/ReDoS#Evil_regexes
 *
 * (a*)+; (a+)*; (x+|a)* ...
 */
static int checkEvilRegex(const lChar32* regex)
{
    srell::u32cmatch match;
    // detect regex like '(a+)*'
    const static srell::u32regex test1(U"[*+][^)]*\\)[*+]");
    try {
        if (srell::regex_search(regex, match, test1))
            return true;
    } catch (...) {
        return false; // although never seen, this could be caused by an SRELL internal error.
    }
    return false;
}

static int generateRegex(const lString32 & searchPattern, srell::u32regex & regexp)
{
    lString32 tmp = removeSoftHyphens(searchPattern);
    const lChar32 *ptr = tmp.data();
    if (checkEvilRegex(ptr))
        return REGEX_IS_EVIL;

    try {
        regexp = srell::u32regex(ptr, srell::regex::ECMAScript);
        // A greater value means more search time for evil regex
        // like '(\w|[^ ])*x[^ ]*'.
        // A smaller value means that not all possible hits for
        // such evil regex are found.
        // Default is 1<<24, but 1<<15 seems to be a good compromise
        // on slow devices.
        regexp.limit_counter = 1<<15;
    } catch (const srell::regex_error &e) {
        return e.code();
    } catch (...) {
        return REGEX_UNDEFINED_ERROR;
    }
    return 0;
}

/* checks if a given searchPattern is a valid regex.
 * returns 0 if searchPattern is a valid regex, an error code otherwise
 * error_collate    = 100;
 * error_ctype      = 101;
 * error_escape     = 102;
 * error_backref    = 103;
 * error_brack      = 104;
 * error_paren      = 105;
 * error_brace      = 106;
 * error_badbrace   = 107;
 * error_range      = 108;
 * error_space      = 109;
 * error_badrepeat  = 110;
 * error_complexity = 111;
 * error_stack      = 112;
 * error_utf8       = 113;
 * error_lookbehind = 200;
 * regex_is_evil    = 666;
 * error_internal   = 999;
 * error_anything_else = -1;
*/
int checkRegex(const lString32 & searchPattern)
{
    srell::u32regex regexp;
    return generateRegex(searchPattern, regexp);
}

/* searching a regex in str starting at pos; forwards
 *
 * returns
 *     REGEX_NOT_FOUND if pattern not found or pattern length is zero
 *                        no changes to pos, endpos, searchPattern
 *     REGEX_FOUND     if pattern found and no softhyphens -> ready to go
 *                        changes pos, endpos
 *     REGEX_FOUND_SOFT_HYPHEN if pattern found and there are softhyphens
 *                        changes searchPattern
 *     REGEX_TOO_COMPLEX if the regex does some kind of ReDoS
 */
static int findRegex( const lString32 & str, int & pos, int & endpos, lString32 & searchPattern )
{
    // only match start of line regex on position 0
    if ( pos != 0 && searchPattern[0] == '^')
        return REGEX_NOT_FOUND;

    static lString32 oldPattern;
    static srell::u32regex regexp;
    // poor mans cache of regexp and str_wo_hyphens across calls
    if (oldPattern != searchPattern || oldPattern == "") {
        if (generateRegex( searchPattern, regexp) != 0) {
            oldPattern = ""; // invalidate cache
            return REGEX_NOT_FOUND;
        }
        oldPattern = searchPattern;
    }

    static lString32 old_str;
    static lString32 str_wo_hyph;
    static bool has_soft_hyphens;
    if (old_str != str) {
        str_wo_hyph = removeSoftHyphens(str);
        has_soft_hyphens = str_wo_hyph.length() != str.length();
        old_str = str;
    }

    const lChar32 *str_arr = str_wo_hyph.data() + pos;

    srell::u32cmatch match;
    int length = 0;
    int start = 0;
    int offs = 0;

    bool search_val;
    do {
        if (offs != 0 && searchPattern[0] == '^' )
            break; // only search '^' at the start of a str

        try {
            search_val = srell::regex_search(str_arr+offs, match, regexp);
        } catch (...) {
            return REGEX_TOO_COMPLEX;
        }
        if (search_val && match.length() > 0) { // skip zero length matches
            length = match.length();
            start = match.position();
            break;
        }
    } while (str_arr[++offs]);

    if (!search_val || length == 0)
        return REGEX_NOT_FOUND;

    if (!has_soft_hyphens) {  //no softhyphens, we are ready
        pos += start + offs;
        endpos = pos + length;
        return REGEX_FOUND;
    }

    // if we have softhyphens in original str, we search for the found pattern
    searchPattern = "";
    for (int i = pos+start; i<pos+start+length; ++i)
        searchPattern += str_arr[i];

    return REGEX_FOUND_SOFT_HYPHEN;
}

/* searches for a regex in str before pos; backwards
 * return: see findRegex()
 */
static int findRegexRev( const lString32 & str, int & pos, int & endpos, lString32 & searchPattern )
{
    if ( pos < 0 )
        return REGEX_NOT_FOUND;

    // poor mans cache of regexp and str_wo_hyphens across calls
    static lString32 oldPattern;
    static srell::u32regex regexp;
    if (oldPattern != searchPattern) {
        if (generateRegex( searchPattern, regexp) != 0)
            return REGEX_NOT_FOUND;
        oldPattern = searchPattern;
    }

    static lString32 old_str;
    static lString32 str_wo_hyph;
    static bool has_soft_hyphens;
    if (old_str != str) {
        str_wo_hyph = removeSoftHyphens(str);
        has_soft_hyphens = str_wo_hyph.length() != str.length();
        old_str = str;
    }

    const lChar32 *str_arr = str_wo_hyph.data();

    srell::u32cmatch match;
    bool found = false;
    int length = 0;
    int match_pos;

    // only search "^" on beginning of a string
    if ( searchPattern[0] == '^') {
        bool search_val;
        try {
            search_val = srell::regex_search(str_arr, match, regexp);
        } catch (...) {
            return REGEX_TOO_COMPLEX;
        }
        if (search_val) {
            found = true;
            length = match.length();
            match_pos = match.position();
        }
    } else {
        int left = 0;
        int right = pos+1;
        int start = (left + right)/2;
        // Doing binary search of the regex from back.
        // Faster than linear search, which will bring double hits.
        // As a (wanted) side effect it will reduce matches by minimizing double hits.
        while ( left < right ) {
            bool search_val;
            try {
                search_val = srell::regex_search((str_arr+start), match, regexp);
            } catch (...) {
                return REGEX_TOO_COMPLEX;
            }

            if (search_val && start + match.position() < right && match.length() > 0) {
                found = true;
                length = match.length();
                match_pos = start + match.position();
                left = match_pos + length;
                if (left >= right)
                    break;
            } else {
                right = start;
            }
            start = (left + right)/2;
        }
    }

    if (!found)
        return REGEX_NOT_FOUND;

    if (!has_soft_hyphens) {  //no softhyphens, we are ready
        pos = match_pos;
        endpos = pos + length;
        return REGEX_FOUND;
    }
    // if we have softhyphens in original str, we search for the found pattern
    searchPattern = "";
    for (int i = match_pos; i<match_pos+length; ++i)
        searchPattern += str_arr[i];

    return REGEX_FOUND_SOFT_HYPHEN;
}

#endif // USE_SRELL_REGEX

static bool findText( const lString32 & str, int & pos, int & endpos, const lString32 & searchPattern, bool patternIsRegex )
{
    lString32 pattern = searchPattern; // will be overwritten by a regex match
    #if USE_SRELL_REGEX == 1
    if (patternIsRegex) {
        int retval = findRegex(str, pos, endpos, pattern);
        if (retval == REGEX_NOT_FOUND)
            return false;
        else if (retval == REGEX_FOUND)
            return true;
        else if (retval == REGEX_TOO_COMPLEX) {
            regexSearchError = REGEX_TOO_COMPLEX;
            return false;
        }
        // if we come here pattern has changed from a regex to the actual string found
    }
    #endif

    int len = pattern.length();
    if ( pos < 0 || pos + len > (int)str.length() )
        return false;
    const lChar32 * s1 = str.c_str() + pos;
    const lChar32 * s2 = pattern.c_str();
    int nlen = str.length() - pos - len;
    for ( int j=0; j<=nlen; j++ ) {
        bool matched = true;
        int nsofthyphens = 0; // There can be soft-hyphen in str, but not in pattern
        for ( int i=0; i<len; i++ ) {
            while ( i+nsofthyphens < nlen && s1[i+nsofthyphens] == UNICODE_SOFT_HYPHEN_CODE ) {
                nsofthyphens += 1;
            }
            if ( s1[i+nsofthyphens] != s2[i] ) {
                matched = false;
                break;
            }
        }
        if ( matched ) {
            endpos = pos + len + nsofthyphens;
            return true;
        }
        s1++;
        pos++;
    }
    return false;
}

static bool findTextRev( const lString32 & str, int & pos, int & endpos, const lString32 & searchPattern, bool patternIsRegex )
{
    lString32 pattern = searchPattern; // may be overwritten by a regex match

    #if USE_SRELL_REGEX == 1
    if (patternIsRegex) {
        int retval = findRegexRev(str, pos, endpos, pattern );
        if (retval == REGEX_NOT_FOUND)
            return false;
        else if (retval == REGEX_FOUND)
            return true;
        else if (retval == REGEX_TOO_COMPLEX) {
            regexSearchError = REGEX_TOO_COMPLEX;
            return false;
        }
        // if we come here pattern has changed from a regex to the actual string found
    }
    #endif

    int len = pattern.length();
    if ( pos+len>(int)str.length() )
        pos = str.length()-len;
    if ( pos < 0 )
        return false;
    const lChar32 * s1 = str.c_str() + pos;
    const lChar32 * s2 = pattern.c_str();
    int nlen = pos;
    for ( int j=nlen; j>=0; j-- ) {
        bool matched = true;
        int nsofthyphens = 0; // There can be soft-hyphen in str, but not in pattern
        for ( int i=0; i<len; i++ ) {
            while ( i+nsofthyphens < nlen && s1[i+nsofthyphens] == UNICODE_SOFT_HYPHEN_CODE ) {
                nsofthyphens += 1;
            }
            if ( s1[i+nsofthyphens] != s2[i] ) {
                matched = false;
                break;
            }
        }
        if ( matched ) {
            endpos = pos + len + nsofthyphens;
            return true;
        }
        s1--;
        pos--;
    }
    return false;
}

inline bool IsWordBoundary( lChar32 ch );

// findTextEnhanced() helpers
static inline bool isSearchSpaceFoldChar(lChar32 ch)
{
    switch (ch) {
        case 0x0009: // CHARACTER TABULATION
        case 0x0020: // SPACE
        case 0x00A0: // NO-BREAK SPACE
        case 0x1680: // OGHAM SPACE MARK
        case 0x2000: // EN QUAD
        case 0x2001: // EM QUAD
        case 0x2002: // EN SPACE
        case 0x2003: // EM SPACE
        case 0x2004: // THREE-PER-EM SPACE
        case 0x2005: // FOUR-PER-EM SPACE
        case 0x2006: // SIX-PER-EM SPACE
        case 0x2007: // FIGURE SPACE
        case 0x2008: // PUNCTUATION SPACE
        case 0x2009: // THIN SPACE
        case 0x200A: // HAIR SPACE
        case 0x202F: // NARROW NO-BREAK SPACE
        case 0x205F: // MEDIUM MATHEMATICAL SPACE
        case 0x3000: // IDEOGRAPHIC SPACE
            return true;
    }
    return false;
}

static inline bool isSearchApostropheFoldChar(lChar32 ch)
{
    switch (ch) {
        case 0x0027: // APOSTROPHE
        case 0x02BC: // MODIFIER LETTER APOSTROPHE
        case 0x055A: // ARMENIAN APOSTROPHE
        case 0x05F3: // HEBREW PUNCTUATION GERESH
        case 0x2018: // LEFT SINGLE QUOTATION MARK
        case 0x2019: // RIGHT SINGLE QUOTATION MARK
        case 0xFF07: // FULLWIDTH APOSTROPHE
            return true;
    }
    return false;
}

static inline bool isSearchHyphenFoldChar(lChar32 ch)
{
    if (ch == 0x2212) // MINUS SIGN
        return true;
#if USE_UTF8PROC == 1
    return utf8proc_category((utf8proc_int32_t)ch) == UTF8PROC_CATEGORY_PD;
#else
    switch (ch) {
        case 0x002D: // HYPHEN-MINUS
        case 0x058A: // ARMENIAN HYPHEN
        case 0x05BE: // HEBREW PUNCTUATION MAQAF
        case 0x1400: // CANADIAN SYLLABICS HYPHEN
        case 0x1806: // MONGOLIAN TODO SOFT HYPHEN
        case 0x2010: // HYPHEN
        case 0x2011: // NON-BREAKING HYPHEN
        case 0x2012: // FIGURE DASH
        case 0x2013: // EN DASH
        case 0x2014: // EM DASH
        case 0x2015: // HORIZONTAL BAR
        case 0x2E17: // DOUBLE OBLIQUE HYPHEN
        case 0x2E1A: // HYPHEN WITH DIAERESIS
        case 0x2E3A: // TWO-EM DASH
        case 0x2E3B: // THREE-EM DASH
        case 0x2E40: // DOUBLE HYPHEN
        case 0x2E5D: // OBLIQUE HYPHEN
        case 0x301C: // WAVE DASH
        case 0x3030: // WAVY DASH
        case 0x30A0: // KATAKANA-HIRAGANA DOUBLE HYPHEN
        case 0xFE31: // PRESENTATION FORM FOR VERTICAL EM DASH
        case 0xFE32: // PRESENTATION FORM FOR VERTICAL EN DASH
        case 0xFE58: // SMALL EM DASH
        case 0xFE63: // SMALL HYPHEN-MINUS
        case 0xFF0D: // FULLWIDTH HYPHEN-MINUS
            return true;
    }
    return false;
#endif
}

static inline bool isSearchIgnorableFormatControlChar(lChar32 ch)
{
    switch (ch) {
        case 0x061C: // ARABIC LETTER MARK
        case 0x0640: // ARABIC TATWEEL
        case 0x1806: // MONGOLIAN TODO SOFT HYPHEN
        case 0x200B: // ZERO WIDTH SPACE
        case 0x200C: // ZERO WIDTH NON-JOINER
        case 0x200D: // ZERO WIDTH JOINER
        case 0x200E: // LEFT-TO-RIGHT MARK
        case 0x200F: // RIGHT-TO-LEFT MARK
        case 0x202A: // LEFT-TO-RIGHT EMBEDDING
        case 0x202B: // RIGHT-TO-LEFT EMBEDDING
        case 0x202C: // POP DIRECTIONAL FORMATTING
        case 0x202D: // LEFT-TO-RIGHT OVERRIDE
        case 0x202E: // RIGHT-TO-LEFT OVERRIDE
        case 0x2060: // WORD JOINER
        case 0x2066: // LEFT-TO-RIGHT ISOLATE
        case 0x2067: // RIGHT-TO-LEFT ISOLATE
        case 0x2068: // FIRST STRONG ISOLATE
        case 0x2069: // POP DIRECTIONAL ISOLATE
        case 0xFEFF: // ZERO WIDTH NO-BREAK SPACE
            return true;
    }
    return false;
}

static inline lChar32 foldFindTextChar(lChar32 ch, lUInt32 searchFlags)
{
    // Handle explicit punctuation/space folds and optional format/control chars.
    // These have a narrower notion of equivalence than a general Unicode normalizer.
    // (We intentionally fold only a small, explicit set of characters that are common
    // in book text search and cheap to map back to original DOM offsets. Web browsers
    // often go further thanks to larger search buffers or ICU-powered matchers)
    //
    // Also note that punctuation folding is not Unicode canonical normalization:
    // canonical equivalence is about different encodings of the same text
    // (for example precomposed U+00E9 "é" versus "e" + COMBINING ACUTE ACCENT).
    // That work, when enabled with its own flag, happens in the decomposition
    // helpers below; keep this helper limited to one-codepoint folds.
    //
    // Soft hyphen stays unconditionally ignored for historical search behavior.
    // IGNORE_FORMAT_CONTROL_CHARS extends that idea to other discretionary format
    // characters (tatweel, zero-width spaces/word joiners, BiDi controls). This
    // also includes ZWNJ/ZWJ, which is intentionally more aggressive and may hide
    // orthographic distinctions in some scripts.
    if (ch == UNICODE_SOFT_HYPHEN_CODE)
        return 0;
    if ((searchFlags & LDOM_FIND_TEXT_IGNORE_FORMAT_CONTROL_CHARS)
            && isSearchIgnorableFormatControlChar(ch))
        return 0;
    if ((searchFlags & (LDOM_FIND_TEXT_FOLD_SPACES | LDOM_FIND_TEXT_COLLAPSE_CONSECUTIVE_SPACES)) && isSearchSpaceFoldChar(ch))
        return U' ';
    if ((searchFlags & LDOM_FIND_TEXT_FOLD_APOSTROPHES) && isSearchApostropheFoldChar(ch))
        return U'\'';
    if ((searchFlags & LDOM_FIND_TEXT_FOLD_HYPHENS) && isSearchHyphenFoldChar(ch))
        return U'-';
    return ch;
}

static inline int getFindTextCombiningClass(lChar32 ch)
{
#if USE_UTF8PROC == 1
    const utf8proc_property_t * prop = utf8proc_get_property(ch);
    return prop ? prop->combining_class : 0;
#else
    (void)ch;
    return 0;
#endif
}

static inline bool isFindTextDiacriticMark(lChar32 ch)
{
#if USE_UTF8PROC == 1
    utf8proc_category_t category = utf8proc_category((utf8proc_int32_t)ch);
    return category == UTF8PROC_CATEGORY_MN
        || category == UTF8PROC_CATEGORY_MC
        || category == UTF8PROC_CATEGORY_ME;
#else
    (void)ch;
    return false;
#endif
}

// Current worst-case compatibility decomposition with utf8proc is U+FDFA,
// which expands to 18 codepoints. Keep enough room for the full expanded form
// so normalization does not silently fall back to the original character.
static const int FIND_TEXT_MAX_DECOMPOSED_CODEPOINTS = 18;

static int decomposeFindTextChar(lChar32 ch, lUInt32 searchFlags, lChar32 * decomposed, int capacity)
{
#if USE_UTF8PROC == 1
    utf8proc_int32_t codepoints[FIND_TEXT_MAX_DECOMPOSED_CODEPOINTS];
    utf8proc_option_t options = UTF8PROC_DECOMPOSE;
    if ((searchFlags & LDOM_FIND_TEXT_NORMALIZE_COMPATIBILITY) != 0)
        options = (utf8proc_option_t)(options | UTF8PROC_COMPAT);
    utf8proc_ssize_t count = utf8proc_decompose_char((utf8proc_int32_t)ch, codepoints,
            FIND_TEXT_MAX_DECOMPOSED_CODEPOINTS, options, NULL);
    if (count > 0 && count <= capacity) {
        for (int i = 0; i < count; i++)
            decomposed[i] = (lChar32)codepoints[i];
        return (int)count;
    }
#else
    (void)searchFlags;
#endif
    decomposed[0] = ch;
    return 1;
}

// Enhanced search works on a transient per-block buffer rather than matching
// directly on DOM text nodes. These tiny structs keep the transformed search
// text tied back to original node/offset pairs so a match can still become a
// precise ldomXRange afterwards.
struct EnhancedSearchCharOrigin {
    ldomNode * node;
    int offset;

    EnhancedSearchCharOrigin()
        : node(NULL), offset(0) {}
    EnhancedSearchCharOrigin(ldomNode * node_, int offset_)
        : node(node_), offset(offset_) {}
};

// One normalized search unit waiting to be flushed to the folded buffer.
// When canonical/compatibility normalization is enabled, one source codepoint
// may become multiple output codepoints, and combining marks may need to be
// reordered before they are appended to the searchable text buffer.
struct EnhancedSearchCanonicalUnit {
    lChar32 ch;
    EnhancedSearchCharOrigin origin;
    int combiningClass;

    EnhancedSearchCanonicalUnit()
        : ch(0), origin(), combiningClass(0) {}
    EnhancedSearchCanonicalUnit(lChar32 ch_, const EnhancedSearchCharOrigin & origin_, int combiningClass_)
        : ch(ch_), origin(origin_), combiningClass(combiningClass_) {}
};

// Folded text for one rendered block, plus enough bookkeeping to map match
// indices in that folded text back to DOM node/offset pairs.
struct EnhancedSearchBlockBuffer {
    lString32 text;
    LVArray<EnhancedSearchCharOrigin> origins;
    ldomXPointerEx firstNode;
    ldomXPointerEx lastNode;
    bool hasNodes;
    LVArray<EnhancedSearchCanonicalUnit> pendingCanonicalUnits;

    EnhancedSearchBlockBuffer()
        : hasNodes(false) {}

    void clear() {
        text.clear();
        origins.clear();
        firstNode.clear();
        lastNode.clear();
        hasNodes = false;
        pendingCanonicalUnits.clear();
    }
};

static void appendFindTextOutputChar(lChar32 ch, const EnhancedSearchCharOrigin & origin, lUInt32 searchFlags, lString32 & output, LVArray<EnhancedSearchCharOrigin> * origins)
{
    // Collapse runs of spaces in the folded output when requested.
    if ((searchFlags & LDOM_FIND_TEXT_COLLAPSE_CONSECUTIVE_SPACES)
            && ch == U' '
            && !output.empty()
            && output[output.length() - 1] == U' ')
        return;
    output += ch;
    if (origins)
        origins->add(origin);
}

// Canonical equivalence is about Unicode strings that should compare equal
// after canonical normalization, such as precomposed U+00E9 "é" and the
// decomposed sequence "e" + COMBINING ACUTE ACCENT. We decompose each source
// codepoint, then order the following combining marks by canonical combining
// class so canonically equivalent sequences build the same search buffer.
//
// Doing this on a small pending segment keeps every normalized output unit tied
// back to its original DOM node/offset. Browser find-in-page implementations
// often work on larger flattened buffers and can postpone that mapping problem;
// here we keep it explicit so one match can still become a precise ldomXRange.
//
// Compatibility normalization is a broader, more permissive decomposition layer:
// it also accepts matches like ligatures or fullwidth forms. Ignore-diacritics
// is intentionally separate because it drops mark characters after
// decomposition, while canonical/compatibility normalization keep them
// significant.
static void sortFindTextCanonicalUnits(LVArray<EnhancedSearchCanonicalUnit> & units, int start)
{
    for (int i = start + 1; i < units.length(); i++) {
        EnhancedSearchCanonicalUnit current = units[i];
        int j = i - 1;
        while (j >= start && units[j].combiningClass > current.combiningClass) {
            units[j + 1] = units[j];
            j--;
        }
        units[j + 1] = current;
    }
}

static void flushFindTextCanonicalUnits(LVArray<EnhancedSearchCanonicalUnit> & units, lUInt32 searchFlags, lString32 & output, LVArray<EnhancedSearchCharOrigin> * origins)
{
    if (units.empty())
        return;
    int markStart = units[0].combiningClass == 0 ? 1 : 0;
    sortFindTextCanonicalUnits(units, markStart);
    for (int i = 0; i < units.length(); i++)
        appendFindTextOutputChar(units[i].ch, units[i].origin, searchFlags, output, origins);
    units.clear();
}

class FindTextFoldContext {
private:
    bool _caseInsensitive;
    lUInt32 _searchFlags;
    bool _decompose;
    bool _ignoreDiacritics;
    bool _reorderCanonicalUnits;
public:
    FindTextFoldContext(bool caseInsensitive, lUInt32 searchFlags)
        : _caseInsensitive(caseInsensitive),
          _searchFlags(searchFlags),
          _decompose((searchFlags & (LDOM_FIND_TEXT_NORMALIZE_CANONICAL | LDOM_FIND_TEXT_NORMALIZE_COMPATIBILITY | LDOM_FIND_TEXT_IGNORE_DIACRITICS)) != 0),
          _ignoreDiacritics((searchFlags & LDOM_FIND_TEXT_IGNORE_DIACRITICS) != 0),
          // Decomposition may emit multiple starter/base codepoints (for example
          // ligatures or Hangul Jamo), but canonical reordering only affects the
          // following combining marks, never the starter/base characters.
          // So, we don't need _reorderCanonicalUnits when ignoring diacritics.
          _reorderCanonicalUnits((searchFlags & (LDOM_FIND_TEXT_NORMALIZE_CANONICAL | LDOM_FIND_TEXT_NORMALIZE_COMPATIBILITY)) != 0
                  && (searchFlags & LDOM_FIND_TEXT_IGNORE_DIACRITICS) == 0) {}

    // Apply the enabled search transforms for one source codepoint and append
    // the resulting searchable units either directly to the folded buffer or
    // temporarily to pendingCanonicalUnits when canonical reordering is needed.
    // 'origin' is the DOM/pattern location of that one input codepoint; 'origins'
    // is the parallel array for the whole folded output buffer, with one entry
    // per emitted output codepoint. One input codepoint may emit 0, 1 or many
    // output codepoints after folding/decomposition, all inheriting that origin.
    void appendSourceChar(lChar32 sourceChar, const EnhancedSearchCharOrigin & origin, lString32 & output,
            LVArray<EnhancedSearchCharOrigin> * origins, LVArray<EnhancedSearchCanonicalUnit> & pendingCanonicalUnits) const
    {
        lChar32 decomposed[FIND_TEXT_MAX_DECOMPOSED_CODEPOINTS];
        int count;
        if ( _decompose ) {
            count = decomposeFindTextChar(sourceChar, _searchFlags, decomposed, FIND_TEXT_MAX_DECOMPOSED_CODEPOINTS);
        }
        else {
            decomposed[0] = sourceChar;
            count = 1;
        }
        for (int i = 0; i < count; i++) {
            lChar32 ch = decomposed[i];
            if (_caseInsensitive)
                lStr_lowercase(&ch, 1);
            ch = foldFindTextChar(ch, _searchFlags); // explicit space/apostrophe/hyphen 1->1 folding
            if (ch == 0) // soft-hyphens
                continue;
            if (_ignoreDiacritics && isFindTextDiacriticMark(ch))
                continue;
            if (_reorderCanonicalUnits) {
                int combiningClass = getFindTextCombiningClass(ch);
                if (combiningClass == 0 && !pendingCanonicalUnits.empty()) {
                    // A new starter/base char ends the previous canonical segment:
                    // reorder its pending combining marks and flush that segment.
                    flushFindTextCanonicalUnits(pendingCanonicalUnits, _searchFlags, output, origins);
                }
                pendingCanonicalUnits.add(EnhancedSearchCanonicalUnit(ch, origin, combiningClass));
            }
            else { // no reordering needed, append as they come
                appendFindTextOutputChar(ch, origin, _searchFlags, output, origins);
            }
        }
    }

};

static lString32 buildFoldedFindTextPattern(const lString32 & pattern, bool caseInsensitive, lUInt32 searchFlags)
{
    lString32 folded;
    folded.reserve(pattern.length());
    FindTextFoldContext foldContext(caseInsensitive, searchFlags);
    LVArray<EnhancedSearchCanonicalUnit> pendingCanonicalUnits;
    for (int i = 0; i < pattern.length(); i++) {
        // Pattern folding needs the same text transform pipeline, but not the
        // DOM back-mapping array used for document text, so origins is NULL.
        EnhancedSearchCharOrigin origin(NULL, i);
        foldContext.appendSourceChar(pattern[i], origin, folded, NULL, pendingCanonicalUnits);
    }
    // appendSourceChar() only queues canonical units when reordering is actually
    // enabled, so this unconditional flush is just a final no-op otherwise.
    flushFindTextCanonicalUnits(pendingCanonicalUnits, searchFlags, folded, NULL);
    return folded;
}

static void appendFoldedNodeTextToSearchBuffer(ldomNode * node, int from, int to, bool caseInsensitive, lUInt32 searchFlags, EnhancedSearchBlockBuffer & buffer)
{
    lString32 text = node->getText();
    FindTextFoldContext foldContext(caseInsensitive, searchFlags);
    if (from < 0)
        from = 0;
    if (to > text.length())
        to = text.length();
    for (int i = from; i < to; i++) {
        EnhancedSearchCharOrigin origin(node, i);
        foldContext.appendSourceChar(text[i], origin, buffer.text, &buffer.origins, buffer.pendingCanonicalUnits);
    }
}

static void appendFindTextMatchRange(const EnhancedSearchBlockBuffer & buffer, int start, int end, ldomXRangeList & ranges)
{
    if (start < 0 || end > buffer.origins.length() || start >= end)
        return;
    // The folded buffer may cover multiple text nodes, but a search result is one
    // logical DOM range delimited by the first and last character that survived
    // folding and took part in the match.
    EnhancedSearchCharOrigin first = buffer.origins[start];
    EnhancedSearchCharOrigin last = buffer.origins[end - 1];
    ranges.add(new ldomXRange(ldomXPointer(first.node, first.offset), ldomXPointer(last.node, last.offset + 1), 1) );
}

static bool buildForwardEnhancedSearchBlock(const ldomXPointerEx & start, const ldomXPointerEx & rangeEnd, bool caseInsensitive, lUInt32 searchFlags, EnhancedSearchBlockBuffer & buffer)
{
    buffer.clear();
    if (start.isNull() || !start.isText())
        return false;

    ldomXPointerEx pos(start);
    ldomNode * block = pos.getThisBlockNode();
    bool allowAcrossTextNodes = (searchFlags & LDOM_FIND_TEXT_MATCH_ACROSS_TEXT_NODES) != 0;
    bool firstNode = true;
    // Buffer only the current rendered block. Even when callers search the whole
    // document (minY=maxY=-1 in ldomDocument::findText()), the enhanced path walks
    // block by block: it never concatenates the full book into one giant buffer.
    while (!pos.isNull() && pos.isText() && pos.getThisBlockNode() == block) {
        if (pos.compare(rangeEnd) > 0 && pos.getNode() != rangeEnd.getNode())
            break;
        if (!buffer.hasNodes)
            buffer.firstNode = pos;
        buffer.lastNode = pos;
        buffer.hasNodes = true;
        int from = firstNode ? start.getOffset() : 0;
        int to = pos.getNode() == rangeEnd.getNode() ? rangeEnd.getOffset() : pos.getNode()->getText().length();
        appendFoldedNodeTextToSearchBuffer(pos.getNode(), from, to, caseInsensitive, searchFlags, buffer);
        firstNode = false;
        if (pos.getNode() == rangeEnd.getNode())
            break;
        if (!allowAcrossTextNodes)
            break;
        ldomXPointerEx next(pos);
        if (!next.nextVisibleText(true))
            break;
        pos = next;
    }
    flushFindTextCanonicalUnits(buffer.pendingCanonicalUnits, searchFlags, buffer.text, &buffer.origins);
    return buffer.hasNodes;
}

static bool buildReverseEnhancedSearchBlock(const ldomXPointerEx & end, const ldomXPointerEx & rangeStart, bool caseInsensitive, lUInt32 searchFlags, EnhancedSearchBlockBuffer & buffer)
{
    buffer.clear();
    if (end.isNull() || !end.isText())
        return false;

    ldomXPointerEx first(end);
    ldomXPointerEx endBlockPos(end);
    ldomNode * block = endBlockPos.getThisBlockNode();
    if ((searchFlags & LDOM_FIND_TEXT_MATCH_ACROSS_TEXT_NODES) != 0) {
        // Reverse search needs the same block-sized folded buffer as forward search,
        // but it starts from the block tail and first rewinds to the earliest visible
        // text node in that block that still belongs to the caller-provided range.
        while (true) {
            ldomXPointerEx prev(first);
            if (!prev.prevVisibleText(true))
                break;
            if (prev.getThisBlockNode() != block)
                break;
            if (prev.getNode() == rangeStart.getNode()) {
                first = prev;
                break;
            }
            if (prev.compare(rangeStart) < 0)
                break;
            first = prev;
        }
    }

    ldomXPointerEx pos(first);
    bool firstNode = true;
    while (!pos.isNull() && pos.isText() && pos.getThisBlockNode() == block) {
        if (!buffer.hasNodes)
            buffer.firstNode = pos;
        buffer.lastNode = pos;
        buffer.hasNodes = true;
        int from = firstNode && pos.getNode() == rangeStart.getNode() ? rangeStart.getOffset() : 0;
        int to = pos.getNode() == end.getNode() ? end.getOffset() : pos.getNode()->getText().length();
        appendFoldedNodeTextToSearchBuffer(pos.getNode(), from, to, caseInsensitive, searchFlags, buffer);
        firstNode = false;
        if (pos.getNode() == end.getNode())
            break;
        if (!pos.nextVisibleText(true))
            break;
    }
    flushFindTextCanonicalUnits(buffer.pendingCanonicalUnits, searchFlags, buffer.text, &buffer.origins);
    return buffer.hasNodes;
}

static bool findTextEnhanced(const lString32 & pattern, bool caseInsensitive, bool reverse, ldomXPointerEx & start, ldomXPointerEx & end, ldomXRangeList & ranges, int maxCount, int maxHeight, int maxHeightCheckStartY, bool checkMaxFromStart, bool patternIsRegex, lUInt32 searchFlags, bool maxHeightCheckStartOnExistingMatch)
{
    ranges.clear();
    if (pattern.empty())
        return false;
    bool wholeWordsOnly = (searchFlags & LDOM_FIND_TEXT_MATCH_WHOLE_WORDS) != 0;

    if (reverse) {
        if (!end.isText()) {
            end.prevVisibleText();
            lString32 txt = end.getNode()->getText();
            end.setOffset(txt.length());
        }
        int firstFoundTextY = -1;
        while (!start.isNull() && !end.isNull() && start.compare(end) <= 0) {
            if (firstFoundTextY != -1 && maxHeight > 0) {
                ldomXPointer p(end.getNode(), end.getOffset());
                int currentTextY = p.toPoint().y;
                if (currentTextY < firstFoundTextY - maxHeight)
                    return ranges.length() > 0;
            }

            EnhancedSearchBlockBuffer block;
            if (!buildReverseEnhancedSearchBlock(end, start, caseInsensitive, searchFlags, block))
                break;

            if (!block.text.empty()) {
                int offs = block.text.length();
                int endpos;
                while (::findTextRev(block.text, offs, endpos, pattern, patternIsRegex)) {
                    if (wholeWordsOnly) {
                        // We reuse the existing word-boundary helpers so whole-word search
                        // stays consistent with word navigation; but unlike then, we treat
                        // hyphens as boundaries so "operate" can match in "co-operate".
                        bool leftBoundary = offs <= 0
                                            || IsWordBoundary(block.text[offs - 1])
                                            || (lGetCharProps(block.text[offs - 1]) & CH_PROP_HYPHEN) != 0;
                        bool rightBoundary = endpos >= block.text.length()
                                            || IsWordBoundary(block.text[endpos])
                                            || (lGetCharProps(block.text[endpos]) & CH_PROP_HYPHEN) != 0;
                        if (!leftBoundary || !rightBoundary) {
                            offs--;
                            continue;
                        }
                    }
                    appendFindTextMatchRange(block, offs, endpos, ranges);
                    if (firstFoundTextY == -1 && maxHeight > 0 && ranges.length() > 0) {
                        ldomXRange * firstRange = ranges[ranges.length() - 1];
                        ldomXPointer p(firstRange->getStart().getNode(), firstRange->getStart().getOffset());
                        int currentTextY = p.toPoint().y;
                        if (maxHeightCheckStartOnExistingMatch && maxHeightCheckStartY != -1)
                            firstFoundTextY = maxHeightCheckStartY;
                        else if (maxHeightCheckStartY == -1 || currentTextY <= maxHeightCheckStartY)
                            firstFoundTextY = currentTextY;
                    }
                    offs--;
                    if (ranges.length() >= maxCount)
                        return true;
                }
            }

            end = block.firstNode;
            if (!end.prevVisibleText())
                break;
            lString32 txt = end.getNode()->getText();
            end.setOffset(txt.length());
        }
    } else {
        if (!start.isText())
            start.nextVisibleText();
        int firstFoundTextY = -1;
        if (checkMaxFromStart) {
            ldomXPointer p(start.getNode(), start.getOffset());
            firstFoundTextY = p.toPoint().y;
        }
        while (!start.isNull() && !end.isNull() && start.compare(end) <= 0) {
            if (firstFoundTextY != -1 && maxHeight > 0) {
                ldomXPointer p(start.getNode(), start.getOffset());
                int currentTextY = p.toPoint().y;
                if ((checkMaxFromStart && currentTextY >= firstFoundTextY + maxHeight) ||
                        currentTextY > firstFoundTextY + maxHeight)
                    return ranges.length() > 0;
            }

            // We work block by block: build a searchable buffer for the current
            // rendered block, pre-processed according to searchFlags, then run
            // the existing matcher on that buffer. For plain search, pattern has
            // already been pre-processed the same way and it will be a plain exact
            // string search (::findText() below); for regex search, the buffer
            // stays raw apart from cross-text-node concatenation.
            EnhancedSearchBlockBuffer block;
            if (!buildForwardEnhancedSearchBlock(start, end, caseInsensitive, searchFlags, block))
                break;

            if (!block.text.empty()) {
                int offs = 0;
                int endpos;
                while (::findText(block.text, offs, endpos, pattern, patternIsRegex)) {
                    if (wholeWordsOnly) {
                        // We reuse the existing word-boundary helpers so whole-word search
                        // stays consistent with word navigation; but unlike them, we treat
                        // hyphens as boundaries so "operate" can match in "co-operate".
                        bool leftBoundary = offs <= 0
                                            || IsWordBoundary(block.text[offs - 1])
                                            || (lGetCharProps(block.text[offs - 1]) & CH_PROP_HYPHEN) != 0;
                        bool rightBoundary = endpos >= block.text.length()
                                            || IsWordBoundary(block.text[endpos])
                                            || (lGetCharProps(block.text[endpos]) & CH_PROP_HYPHEN) != 0;
                        if (!leftBoundary || !rightBoundary) {
                            offs++;
                            continue;
                        }
                    }
                    // Convert match indices in the transient block buffer back to
                    // a DOM range using the per-codepoint origin mapping.
                    appendFindTextMatchRange(block, offs, endpos, ranges);
                    if (firstFoundTextY == -1 && maxHeight > 0 && ranges.length() > 0) {
                        ldomXRange * firstRange = ranges[ranges.length() - 1];
                        ldomXPointer p(firstRange->getStart().getNode(), firstRange->getStart().getOffset());
                        int currentTextY = p.toPoint().y;
                        if (checkMaxFromStart) {
                            if (currentTextY >= firstFoundTextY + maxHeight)
                                return ranges.length() > 0;
                        } else if (maxHeightCheckStartOnExistingMatch && maxHeightCheckStartY != -1) {
                            firstFoundTextY = maxHeightCheckStartY;
                        } else if (maxHeightCheckStartY == -1 || currentTextY >= maxHeightCheckStartY) {
                            firstFoundTextY = currentTextY;
                        }
                    }
                    offs++;
                    if (ranges.length() >= maxCount)
                        return true;
                }
            }

            start = block.lastNode;
            if (!start.nextVisibleText())
                break;
        }
    }
    return ranges.length() > 0;
}
// findTextEnhanced() helpers end

/// searches for specified text inside range
bool ldomXRange::findText( lString32 pattern, bool caseInsensitive, bool reverse, ldomXRangeList & ranges, int maxCount, int maxHeight, int maxHeightCheckStartY, bool checkMaxFromStart, bool patternIsRegex, lUInt32 searchFlags, bool maxHeightCheckStartOnExistingMatch )
{
    #if USE_UTF8PROC != 1
        // In non-utf8proc builds, some flags can't be used: strip them out.
        searchFlags &= ~(LDOM_FIND_TEXT_NORMALIZE_CANONICAL | LDOM_FIND_TEXT_NORMALIZE_COMPATIBILITY | LDOM_FIND_TEXT_IGNORE_DIACRITICS);
    #endif
    bool useEnhancedPlainSearch = !patternIsRegex && searchFlags != LDOM_FIND_TEXT_NONE;
    bool useEnhancedRegexSearch = patternIsRegex && (searchFlags & LDOM_FIND_TEXT_MATCH_ACROSS_TEXT_NODES) != 0;
    if (useEnhancedPlainSearch) {
        // This enhanced path stays deliberately narrower than a generic Unicode
        // search engine. It supports only the equivalences we can map back to
        // exact DOM offsets at low cost: cross-text-node matching inside one
        // rendered block, a few explicit punctuation/space folds, and optional
        // canonical or compatibility decomposition/reordering so differently
        // encoded Unicode text can compare equal. Optional ignore-diacritics
        // remains a separate flag because it deliberately drops Unicode mark
        // characters after decomposition: it changes which marks are treated as
        // significant, not just how the same text can be encoded.
        // Process pattern the same way block text will be processed later so
        // the plain matcher can compare two strings that went through the same
        // folding/normalization pipeline.
        pattern = buildFoldedFindTextPattern(pattern, caseInsensitive, searchFlags);
    } else if (useEnhancedRegexSearch) {
        // Regex can also search across visible text nodes when explicitly asked
        // to do so with MATCH_ACROSS_TEXT_NODES, but it always runs on the raw
        // per-block text buffer. We intentionally ignore the other enhancement
        // flags here so regexp syntax still means exactly what the regexp user
        // wrote, instead of acting on a folded/normalized shadow string.
        searchFlags = LDOM_FIND_TEXT_MATCH_ACROSS_TEXT_NODES;
        #if USE_SRELL_REGEX == 1
            if ( caseInsensitive )
                lowercasePattern( pattern );
        #endif
    } else if ( caseInsensitive ) {
        #if USE_SRELL_REGEX != 1
            pattern.lowercase();
        #else
            if ( !patternIsRegex )
                pattern.lowercase();
            else
                lowercasePattern( pattern );
        #endif
    }
    ranges.clear();
    if ( pattern.empty() )
        return false;
    if ( useEnhancedPlainSearch || useEnhancedRegexSearch ) {
        // Enhanced search needs the block buffer/origin mapping path.
        return findTextEnhanced(pattern, caseInsensitive, reverse, _start, _end, ranges, maxCount, maxHeight, maxHeightCheckStartY, checkMaxFromStart, patternIsRegex, searchFlags, maxHeightCheckStartOnExistingMatch);
    }
    if ( reverse ) {
        // reverse search
        if ( !_end.isText() ) {
            _end.prevVisibleText();
            lString32 txt = _end.getNode()->getText();
            _end.setOffset(txt.length());
        }
        int firstFoundTextY = -1;
        while ( !isNull() ) {

            lString32 txt = _end.getNode()->getText();
            int offs = _end.getOffset();
            int endpos;

            if ( firstFoundTextY!=-1 && maxHeight>0 ) {
                ldomXPointer p( _end.getNode(), offs );
                int currentTextY = p.toPoint().y;
                if ( currentTextY<firstFoundTextY-maxHeight )
                    return ranges.length()>0;
            }

            if ( caseInsensitive )
                txt.lowercase();

            while ( ::findTextRev( txt, offs, endpos, pattern, patternIsRegex ) ) {
                if ( firstFoundTextY==-1 && maxHeight>0 ) {
                    ldomXPointer p( _end.getNode(), offs );
                    int currentTextY = p.toPoint().y;
                    if (maxHeightCheckStartOnExistingMatch && maxHeightCheckStartY != -1)
                        firstFoundTextY = maxHeightCheckStartY;
                    else if (maxHeightCheckStartY == -1 || currentTextY <= maxHeightCheckStartY)
                        firstFoundTextY = currentTextY;
                }
                ranges.add( new ldomXRange(ldomXPointerEx(_end.getNode(), offs), ldomXPointerEx(_end.getNode(), endpos), 1) );
                offs--;
            }
            if ( !_end.prevVisibleText() )
                break;
            txt = _end.getNode()->getText();
            _end.setOffset(txt.length());
            if ( ranges.length() >= maxCount )
                break;
        }
    } else {
        // direct search
        if ( !_start.isText() )
            _start.nextVisibleText();
        int firstFoundTextY = -1;
        if (checkMaxFromStart) {
			ldomXPointer p( _start.getNode(), _start.getOffset() );
			firstFoundTextY = p.toPoint().y;
		}
        while ( !isNull() ) {
            int offs = _start.getOffset();
            int endpos;

            if ( firstFoundTextY!=-1 && maxHeight>0 ) {
                ldomXPointer p( _start.getNode(), offs );
                int currentTextY = p.toPoint().y;
                if ( (checkMaxFromStart && currentTextY>=firstFoundTextY+maxHeight) ||
					currentTextY>firstFoundTextY+maxHeight )
                    return ranges.length()>0;
            }

            lString32 txt = _start.getNode()->getText();
            if ( caseInsensitive )
                txt.lowercase();

            while ( ::findText( txt, offs, endpos, pattern, patternIsRegex ) ) {
                if ( firstFoundTextY==-1 && maxHeight>0 ) {
                    ldomXPointer p( _start.getNode(), offs );
                    int currentTextY = p.toPoint().y;
                    if (checkMaxFromStart) {
                        if ( currentTextY>=firstFoundTextY+maxHeight )
                            return ranges.length()>0;
                    } else {
                        if (maxHeightCheckStartOnExistingMatch && maxHeightCheckStartY != -1)
                            firstFoundTextY = maxHeightCheckStartY;
                        else if (maxHeightCheckStartY == -1 || currentTextY >= maxHeightCheckStartY)
                            firstFoundTextY = currentTextY;
                    }
                }
                ranges.add( new ldomXRange(ldomXPointerEx(_start.getNode(), offs), ldomXPointerEx(_start.getNode(), endpos), 1) );
                offs++;
            }
            if ( !_start.nextVisibleText() )
                break;
            if ( ranges.length() >= maxCount )
                break;
        }
    }
    return ranges.length() > 0;
}

/// fill marked ranges list
// Transform a list of ldomXRange (start and end xpointers) into a list
// of ldomMarkedRange (start and end point coordinates) for native
// drawing of highlights
void ldomXRangeList::getRanges( ldomMarkedRangeList &dst )
{
    dst.clear();
    if ( empty() )
        return;
    for ( int i=0; i<length(); i++ ) {
        ldomXRange * range = get(i);
        if (range->getFlags() < 0x10) {
            // Legacy marks drawing: make a single ldomMarkedRange spanning
            // multiple lines, assuming full width LTR paragraphs)
            // (Updated to use toPoint(extended=true) to have them shifted
            // by the margins and paddings of final blocks, to be compatible
            // with getSegmentRects() below that does that internally.)
            lvPoint ptStart = range->getStart().toPoint(true);
            lvPoint ptEnd = range->getEnd().toPoint(true);
            // LVE:DEBUG
            // CRLog::trace("selectRange( %d,%d : %d,%d : %s, %s )", ptStart.x, ptStart.y, ptEnd.x, ptEnd.y,
            //              LCSTR(range->getStart().toString()), LCSTR(range->getEnd().toString()) );
            if ( ptStart.y > ptEnd.y || ( ptStart.y == ptEnd.y && ptStart.x >= ptEnd.x ) ) {
                // Swap ptStart and ptEnd if coordinates seems inverted (or we would
                // get item->empty()), which is needed for bidi/rtl.
                // Hoping this has no side effect.
                lvPoint ptTmp = ptStart;
                ptStart = ptEnd;
                ptEnd = ptTmp;
            }
            ldomMarkedRange * item = new ldomMarkedRange( ptStart, ptEnd, range->getFlags() );
            if ( !item->empty() )
                dst.add( item );
            else
                delete item;
        }
        else {
            // Enhanced marks drawing: from a single ldomXRange, make multiple segmented
            // ldomMarkedRange, each spanning a single line.
            bool includeImages = range->getFlags() & 0x100;
            LVArray<lvRect> rects;
            range->getSegmentRects(rects, includeImages);
            for (int i=0; i<rects.length(); i++) {
                lvRect r = rects[i];
                // printf("r %d %dx%d %dx%d\n", i, r.topLeft().x, r.topLeft().y, r.bottomRight().x, r.bottomRight().y);
                ldomMarkedRange * item = new ldomMarkedRange( r.topLeft(), r.bottomRight(), range->getFlags() );
                if ( !item->empty() )
                    dst.add( item );
                else
                    delete item;
            }
        }
    }
}

/// fill text selection list by splitting text into monotonic flags ranges
void ldomXRangeList::splitText( ldomMarkedTextList &dst, ldomNode * textNodeToSplit )
{
    lString32 text = textNodeToSplit->getText();
    if ( length()==0 ) {
        dst.add( new ldomMarkedText( text, 0, 0 ) );
        return;
    }
    ldomXRange textRange( textNodeToSplit );
    ldomXRangeList ranges;
    ranges.add( new ldomXRange(textRange) );
    int i;
    for ( i=0; i<length(); i++ ) {
        ranges.split( get(i) );
    }
    for ( i=0; i<ranges.length(); i++ ) {
        ldomXRange * r = ranges[i];
        int start = r->getStart().getOffset();
        int end = r->getEnd().getOffset();
        if ( end>start )
            dst.add( new ldomMarkedText( text.substr(start, end-start), r->getFlags(), start ) );
    }
    /*
    if ( dst.length() ) {
        CRLog::debug(" splitted: ");
        for ( int k=0; k<dst.length(); k++ ) {
            CRLog::debug("    (%d, %d) %s", dst[k]->offset, dst[k]->flags, UnicodeToUtf8(dst[k]->text).c_str());
        }
    }
    */
}

/// returns rectangle (in doc coordinates) for range. Returns true if found.
// Note that this works correctly only when start and end are in the
// same text node.
bool ldomXRange::getRectEx( lvRect & rect, bool & isSingleLine )
{
    isSingleLine = false;
    if ( isNull() )
        return false;
    // get start and end rects
    lvRect rc1;
    lvRect rc2;
    // inner=true if enhanced rendering, to directly get the inner coordinates,
    // so no need to compute paddings (as done below for legacy rendering)
    if ( !getStart().getRect(rc1, true) || !getEnd().getRect(rc2, true) )
        return false;
    ldomNode * finalNode1 = getStart().getFinalNode();
    ldomNode * finalNode2 = getEnd().getFinalNode();
    if ( !finalNode1 || !finalNode2 ) {
        // Shouldn't happen, but prevent a segfault in case some other bug
        // in initNodeRendMethod made some text not having an erm_final ancestor.
        if ( !finalNode1 )
            printf("CRE WARNING: no final parent for range start %s\n", UnicodeToLocal(getStart().toString()).c_str());
        if ( !finalNode2 )
            printf("CRE WARNING: no final parent for range end %s\n", UnicodeToLocal(getEnd().toString()).c_str());
        return false;
    }
    RenderRectAccessor fmt1(finalNode1);
    RenderRectAccessor fmt2(finalNode2);
    // In legacy mode, we just got the erm_final coordinates, and we must
    // compute and add left/top border and padding (using rc.width() as
    // the base for % is wrong here, and so is rc.height() for padding top)
    if ( ! RENDER_RECT_HAS_FLAG(fmt1, INNER_FIELDS_SET) ) {
        int padding_left = measureBorder(finalNode1,3) + lengthToPx(finalNode1, finalNode1->getStyle()->padding[0], fmt1.getWidth());
        int padding_top = measureBorder(finalNode1,0) + lengthToPx(finalNode1, finalNode1->getStyle()->padding[2], fmt1.getWidth());
        rc1.top += padding_top;
        rc1.left += padding_left;
        rc1.right += padding_left;
        rc1.bottom += padding_top;
    }
    if ( ! RENDER_RECT_HAS_FLAG(fmt2, INNER_FIELDS_SET) ) {
        int padding_left = measureBorder(finalNode2,3) + lengthToPx(finalNode2, finalNode2->getStyle()->padding[0], fmt2.getWidth());
        int padding_top = measureBorder(finalNode2,0) + lengthToPx(finalNode2, finalNode2->getStyle()->padding[2], fmt2.getWidth());
        rc2.top += padding_top;
        rc2.left += padding_left;
        rc2.right += padding_left;
        rc2.bottom += padding_top;
    }
    if ( rc1.top == rc2.top && rc1.bottom == rc2.bottom ) {
        // on same line
        rect.left = rc1.left;
        rect.top = rc1.top;
        rect.right = rc2.right;
        rect.bottom = rc2.bottom;
        isSingleLine = true;
        return !rect.isEmpty();
    }
    // on different lines
    ldomNode * parent = getNearestCommonParent();
    if ( !parent )
        return false;
    parent->getAbsRect(rect);
    rect.top = rc1.top;
    rect.bottom = rc2.bottom;
    return !rect.isEmpty();
}

// Returns the multiple segments (rectangle for each text line) that
// this ldomXRange spans on the page.
// The text content from S to E on this page will push 4 segments:
//   ......
//   ...S==
//   ======
//   ======
//   ==E..
//   ......
void ldomXRange::getSegmentRects( LVArray<lvRect> & rects, bool includeImages )
{
    bool go_on = true;
    ldomNode *prevFinalNode = NULL; // to add rect when we cross final nodes
    lvRect lineStartRect = lvRect();
    lvRect nodeStartRect = lvRect();

    // There is some needed complexity to properly handle BiDi text
    // where segments may not always get continuous and contiguous.
    // (To appreciate the simpler logic, skip the lineIsBidi sections
    // when reading and ignore the use/set of the following variables.
    // Some comments may still relate to that simpler logic, and
    // may have not been updated for the BiDi complexity.)
    bool lineIsBidi = false;
    bool lineStartRectIsRTL = false;
    int nodeStartRectCtx = RECT_CTX_NONE;
    // See the code handling check_start_bidi_segment below for why this pendingBidiSegment
    lvRect pendingBidiSegment;
    bool hasBidiPendingSegment = false;
    bool forceAddBidiSegment = false;

    // We process range text node by text node (I thought rects' y-coordinates
    // comparisons were valid only for a same text node, but it seems all
    // text on a line get the same .top and .bottom, even if they have a
    // smaller font size - but using ldomXRange.getRectEx() on multiple
    // text nodes gives wrong rects for the last chars on a line...)
    // Note: this has been updated to also grab inline images (the comments
    // may all still mention "text nodes", which should read ok as we
    // masquerade an image as a single char text node in this processing).
    // Note: with the added support for initial-letter, whose rect can extend
    // below the current line height (and that we want as an individual segments),
    // all .top comparisons below have been updated to also compare .bottom.

    // Note: someRect.extend(someOtherRect) and !someRect.isEmpty() expect
    // a rect to have both width and height non-zero. So, make sure
    // in getRectEx() that we always get a rect of width at least 1px,
    // otherwise some lines may not be highlighted.

    // Note: the range end offset is NOT part of the range (it points to the
    // char after, or last char + 1 if it includes the whole text node text)
    ldomXPointerEx rangeEnd = getEnd();
    ldomXPointerEx curPos = ldomXPointerEx( getStart() ); // copy, will change
    if (!curPos.isText() && !(includeImages && curPos.isImage()))
        // we only deal with text nodes (and optionally images): get the first
        go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText();

    bool is_whitespace_pre = false;
    bool check_start_bidi_segment = true; // special care for the first directional segment

    while (go_on) { // new line or new/continued text node
        // We may have (empty or not if not yet pushed) from previous iteration:
        // lineStartRect : char rect for first char of line, even if from another text node
        // nodeStartRect : char rect of current char at curPos (calculated but not included
        //   in previous line), that is now the start of the line
        // The curPos.getRectEx(charRect) we use returns a rect for a single char, with
        // the width of the char. We then "extend" it to the char at end of line (or end
        // of range) to make a segment that we add to the provided &rects.
        // We use getRectEx() with adjusted=true, for fine tuned glyph rectangles
        // that include the excessive left or right side bearing.

        if (!curPos || curPos.isNull() ) {
            // no more text node
            break;
        }
        if (curPos.compare(rangeEnd) >= 0) {
            // after end of range; but if range ends on an image, that image is still
            // part of the range (unlike with text, where it's the char after)
            if ( !includeImages || !rangeEnd.getNode()->isImage() || curPos.compare(rangeEnd) > 0 )
                break;
        }

        ldomNode *curFinalNode = curPos.getFinalNode();
        if (curFinalNode != prevFinalNode) {
            // Force a new segment if we're crossing final nodes, that is, when
            // we're no more in the same inline context (so we get a new segment
            // for each table cells that may happen to be rendered on the same line)
            if ( lineIsBidi ) {
                if ( hasBidiPendingSegment ) {
                    // If the selection spans multiple paragraphs, we can merge any
                    // pending segment on the last line of a previous paragraph as
                    // the selection does not end there.
                    lineStartRect.extend(pendingBidiSegment);
                    hasBidiPendingSegment = false;
                }
            }
            if (! lineStartRect.isEmpty()) {
                rects.add( lineStartRect );
                forceAddBidiSegment = false; // no longer at play
                lineStartRect = lvRect(); // reset
                lineStartRectIsRTL = false;
                lineIsBidi = false;
            }
            prevFinalNode = curFinalNode;
        }

        int startOffset = curPos.getOffset();
        lString32 nodeText = curPos.getText();
        int textLen = nodeText.length();

        if (startOffset == 0) { // new text node
            nodeStartRect = lvRect(); // reset
            nodeStartRectCtx = RECT_CTX_NONE;
            if (textLen == 0) { // empty text node (not sure that can happen)
                // But it can happen when the node is an image
                if ( includeImages && curPos.getNode()->isImage() ) {
                    // We can pretend (for the whole code that follows) that the image
                    // is a text node of a single char (doesn't really matter which
                    // char, but let's use U+FFFC Object Replacement Character)
                    nodeText = U"\xFFFC";
                    textLen = 1;
                }
                else {
                    go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText();
                    continue;
                }
            }
            ldomNode * parent = curPos.getNode()->getParentNode();
            is_whitespace_pre = !parent->getStyle().isNull() && parent->getStyle()->white_space >= css_ws_pre_line;
        }
        // Skip space at start of node or at start of new line
        // (the XML parser made sure we always have a single space
        // at boundaries)
        if (nodeText[startOffset] == ' ' && !is_whitespace_pre) {
            startOffset += 1;
            nodeStartRect = lvRect(); // reset
            nodeStartRectCtx = RECT_CTX_NONE;
        }
        if (startOffset >= textLen) { // no more text in this node (or single space node)
            go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText();
            nodeStartRect = lvRect(); // reset
            nodeStartRectCtx = RECT_CTX_NONE;
            continue;
        }
        curPos.setOffset(startOffset);
        if (nodeStartRect.isEmpty()) { // otherwise, we re-use the one left from previous loop
            // getRectEx() seems to fail on a single no-break-space, but we
            // are not supposed to see a no-br space at start of line.
            // Anyway, try next chars if first one(s) fails
            while (startOffset <= textLen-2 && !curPos.getRectEx(nodeStartRect, true, &nodeStartRectCtx)) {
                // printf("#### curPos.getRectEx(nodeStartRect:%d) failed\n", startOffset);
                startOffset++;
                curPos.setOffset(startOffset);
                nodeStartRect = lvRect(); // reset
                nodeStartRectCtx = RECT_CTX_NONE;
            }
            // last try with the last char (startOffset = textLen-1):
            if (nodeStartRect.isEmpty() && !curPos.getRectEx(nodeStartRect, true, &nodeStartRectCtx)) {
                // printf("#### curPos.getRectEx(nodeStartRect) failed\n");
                // getRectEx() returns false when a node is invisible, so we just
                // go processing next text node on failure (it may fail for other
                // reasons that we won't notice, except for may be holes in the
                // highlighting)
                go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText(); // skip this text node
                nodeStartRect = lvRect(); // reset
                nodeStartRectCtx = RECT_CTX_NONE;
                continue;
            }
        }
        if ( check_start_bidi_segment ) {
            check_start_bidi_segment = false;
            // If in a BiDi RTL paragraph, the range/selection starts in the middle of a LTR segment
            // and the selection includes more followup RTL text on that line, we will have
            // a hole (the first part of the LTR segment between the RTL text on its left
            // and the 2nd part of the LTR segment on its right).
            // We should add the Rect for the first (LTR) segment as soon as we meet any RTL text.
            bool startIsRtl = (nodeStartRectCtx & RECT_CTX_IS_RTL) != 0;
            bool paraIsRtl = (nodeStartRectCtx & RECT_CTX_IN_RTL_PARA) != 0;
            if ( startIsRtl != paraIsRtl ) {
                // We are on a BiDi line and start with a different direction:
                // in a RTL para, a LTR segment. If that LTR segment has preceeding
                // LTR chars (not in the selection) on that line, and we later meet
                // RTL text, we can't merge them (or we would include these preceeding
                // LTR chars in the rect.
                // Look back to find a non-space char (we skip spaces as they are not
                // included in rects at boundaries, and they could be in either segments,
                // and it feels they should not have any say in if we merge or not).
                forceAddBidiSegment = false;
                ldomXPointerEx prevPos = curPos;
                while ( prevPos.prevVisibleChar(false) ) { // look back
                    lChar32 c = prevPos.getChar();
                    if ( c == 0 || (lGetCharProps(c) & CH_PROP_SPACE) ) // end of text node or space
                        continue;
                    lvRect prevCharRect;
                    int prevCharRectCtx;
                    if ( prevPos.getRectEx(prevCharRect, true, &prevCharRectCtx) ) {
                        bool prevIsRtl = (prevCharRectCtx & RECT_CTX_IS_RTL) != 0;
                        if ( prevIsRtl == startIsRtl && prevCharRect.top == nodeStartRect.top
                                && prevCharRect.bottom == nodeStartRect.bottom ) {
                            // On a same paragraph and on a same line, and what comes before is
                            // in the same direction: we should not merge our first segments.
                            forceAddBidiSegment = true;
                        }
                    }
                    break;
                }
            }
            // Note: the whole pendingBidiSegment stuff serves the same role for the end of selection;
            // we need to keep track of it all along as we don't know when we will meet the end
            // of selection.
        }
        if (lineStartRect.isEmpty()) {
            lineStartRect = nodeStartRect; // re-use the one already computed
            lineStartRectIsRTL = (nodeStartRectCtx & RECT_CTX_IS_RTL) != 0;
            lineIsBidi = (nodeStartRectCtx & RECT_CTX_IN_BIDI_LINE) != 0;
        }
        // This would help noticing a line-feed-back-to-start-of-line:
        //   else if (nodeStartRect.left < lineStartRect.right)
        // but it makes a 2-lines-tall single segment if text-indent is larger
        // than previous line end.
        // So, use .top comparison, but also split if a different height starts
        // on the same top (currently, this can happen only with initial-letter)
        else if (nodeStartRect.top > lineStartRect.top
                || (nodeStartRect.top == lineStartRect.top && nodeStartRect.bottom != lineStartRect.bottom)) {
            // We ended last node on a line, but a new node starts (or previous
            // one continues) on a different line.
            if ( hasBidiPendingSegment ) {
                // Not the end of range: we can merge back any pending
                // segment into the current segment we will be adding
                lineStartRect.extend(pendingBidiSegment);
                hasBidiPendingSegment = false;
            }
            rects.add( lineStartRect );
            forceAddBidiSegment = false; // no longer at play
            lineStartRect = nodeStartRect; // start line on current node
            lineStartRectIsRTL = (nodeStartRectCtx & RECT_CTX_IS_RTL) != 0;
            lineIsBidi = (nodeStartRectCtx & RECT_CTX_IN_BIDI_LINE) != 0;
        }
        else if ( lineIsBidi ) {
            // Next text node in a BiDi line: we need to check for a change of direction
            bool nodeStartIsRTL = (nodeStartRectCtx & RECT_CTX_IS_RTL) != 0;
            if (lineStartRectIsRTL == nodeStartIsRTL) {
                // No direction change: keep accumulating in lineStartRect
            }
            else { // direction change
                bool paraIsRTL = (nodeStartRectCtx & RECT_CTX_IN_RTL_PARA) != 0;
                if ( hasBidiPendingSegment ) {
                    // We had a pending segment (from a non-paragraph direction),
                    // so we're back into the paragraph direction: we can
                    // merge it back into our current segment
                    lineStartRect.extend(pendingBidiSegment);
                    hasBidiPendingSegment = false;
                }
                if ( forceAddBidiSegment ) {
                    // We end the first non-para-direction segment: it can't grow, add it
                    rects.add( lineStartRect );
                    forceAddBidiSegment = false;
                    lineStartRect = nodeStartRect;
                }
                else if ( nodeStartIsRTL != paraIsRTL ) {
                    // New segment in a non-para-direction: we may end selection on it,
                    // keep previous rect (in the para direction) pending, we'll merge
                    // it back if end of line or new text in the para direction is met
                    // before end of range.
                    pendingBidiSegment = lineStartRect;
                    hasBidiPendingSegment = true;
                    // And start a new segment for this non-para-direction text
                    lineStartRect = nodeStartRect;
                }
                else { // nodeStartIsRTL == paraIsRTL
                    // We can go on extending the previous non-para-direction lineStartRect
                    // with coming up para-direction text
                }
                lineStartRectIsRTL = nodeStartIsRTL;
            }
        }

        // 1) Look if text node contains end of range (probably the case
        // when only a few words are highlighted)
        // (If BiDi line, we can't take that shortcut and we need to iterate
        // char by char: fall through to section 3)
        if ( !lineIsBidi && curPos.getNode() == rangeEnd.getNode() && rangeEnd.getOffset() <= textLen ) {
            lvRect curCharRect;
            int curCharRectCtx;
            curPos.setOffset(rangeEnd.getOffset() - 1); // Range end is not part of the range
            if (!curPos.getRectEx(curCharRect, true, &curCharRectCtx)) {
                // printf("#### curPos.getRectEx(textLen=%d) failed\n", textLen);
                go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText(); // skip this text node
                nodeStartRect = lvRect(); // reset
                nodeStartRectCtx = RECT_CTX_NONE;
                continue;
            }
            if (curCharRect.top == nodeStartRect.top && curCharRect.bottom == nodeStartRect.bottom) { // end of range is on current line
                // (Two offsets in a same text node with the same top/bottom are on the same line)
                lineStartRect.extend(curCharRect);
                // lineStartRect will be added after loop exit
                break; // we're done
            }
        }

        // 2) Look if the full text node is contained on the line
        // (If BiDi line, we can't take that shortcut and we need to iterate
        // char by char: fall through to section 3)
        if ( !lineIsBidi ) {
            // Ignore (possibly collapsed) space at end of text node
            curPos.setOffset(nodeText[textLen-1] == ' ' && !is_whitespace_pre ? textLen-2 : textLen-1);
            lvRect curCharRect;
            int curCharRectCtx;
            if (!curPos.getRectEx(curCharRect, true, &curCharRectCtx)) {
                // printf("#### curPos.getRectEx(textLen=%d) failed\n", textLen);
                go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText(); // skip this text node
                nodeStartRect = lvRect(); // reset
                nodeStartRectCtx = RECT_CTX_NONE;
                continue;
            }
            if (curCharRect.top == nodeStartRect.top && curCharRect.bottom == nodeStartRect.bottom) {
                // Extend line up to the end of this node, but don't add it yet,
                // lineStartRect can still be extended with (parts of) next text nodes
                lineStartRect.extend(curCharRect);
                nodeStartRect  = lvRect(); // reset
                nodeStartRectCtx = RECT_CTX_NONE;
                go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText(); // go processing next text node
                continue;
            }
        }

        // 3) Current text node's end is not on our line:
        // scan it char by char to see where it changes line
        // (we could use binary search to reduce the number of iterations)
        curPos.setOffset(startOffset);
        lvRect prevCharRect = nodeStartRect;

        int i;
        for (i=startOffset+1; i<=textLen-1; i++) {
            // skip spaces (but let soft-hyphens in, so they are part of the
            // highlight when they are shown at end of line)
            lChar32 c = nodeText[i];
            curPos.setOffset(i);
            if (c == ' ' && !is_whitespace_pre) { // || c == 0x00AD)
                continue;
            }
            lvRect curCharRect;
            int curCharRectCtx;
            if (!curPos.getRectEx(curCharRect, true, &curCharRectCtx)) {
                // printf("#### curPos.getRectEx(char=%d) failed\n", i);
                // Can happen with non-break-space and may be others,
                // just try with next char
                continue;
            }
            if (curPos.compare(rangeEnd) >= 0) {
                // Unless BiDi and we didn't take that shortcut, it should not
                // happen, we should have dealt with it as 1)
                // printf("??????????? curPos.getRectEx(char=%d) end of range\n", i);
                if ( ! prevCharRect.isEmpty() ) {
                    lineStartRect.extend(prevCharRect);
                }
                // The code after the while loop will finalize it all:
                // add any pending segment, and add the current segment
                go_on = false;
                break;
            }
            if (curCharRect.top != nodeStartRect.top || curCharRect.bottom != nodeStartRect.bottom) { // no longer on the same line
                // Unless BiDi and we didn't take that shortcut, it should not
                // happen, we should have dealt with it as 2)
                if ( ! prevCharRect.isEmpty() ) {
                    // We got previously a rect on this line: it's the end of line
                    lineStartRect.extend(prevCharRect);
                }
                if ( hasBidiPendingSegment ) {
                    // Not the end of range: we can merge back any pending
                    // segment into the current segment we will be adding
                    lineStartRect.extend(pendingBidiSegment);
                    hasBidiPendingSegment = false;
                }
                if (! lineStartRect.isEmpty()) {
                    rects.add( lineStartRect );
                }
                forceAddBidiSegment = false; // no longer at play
                // Continue with this text node, but on a new line
                nodeStartRect = curCharRect;
                nodeStartRectCtx = curCharRectCtx;
                lineStartRect = lvRect(); // reset
                lineStartRectIsRTL = (curCharRectCtx & RECT_CTX_IS_RTL) != 0;
                lineIsBidi = (curCharRectCtx & RECT_CTX_IN_BIDI_LINE) != 0;
                break; // break for loop, continue while loop with same node on new line
            }
            if ( lineIsBidi ) {
                // In BiDi line: check if direction changed
                bool curIsRTL = (curCharRectCtx & RECT_CTX_IS_RTL) != 0;
                if (lineStartRectIsRTL == curIsRTL) {
                    // No direction change: keep accumulating in lineStartRect
                }
                else { // direction change
                    if ( ! prevCharRect.isEmpty() ) {
                        // Extend lineStartRect to last previous-direction char rect
                        lineStartRect.extend(prevCharRect);
                    }
                    if ( ! lineStartRect.isEmpty() ) {
                        // We have a previous-direction segment
                        bool paraIsRTL = (curCharRectCtx & RECT_CTX_IN_RTL_PARA) != 0;
                        if ( hasBidiPendingSegment ) {
                            // We had a pending segment (from a non-paragraph direction),
                            // so we're back into the paragraph direction: we can
                            // merge it back into our current segment
                            lineStartRect.extend(pendingBidiSegment);
                            hasBidiPendingSegment = false;
                        }
                        if ( forceAddBidiSegment ) {
                            // We end the first non-para-direction segment: it can't grow, add it
                            rects.add( lineStartRect );
                            forceAddBidiSegment = false;
                            lineStartRect = curCharRect;
                        }
                        else if ( curIsRTL != paraIsRTL ) {
                            // New segment in a non-para-direction: we may end selection on it,
                            // keep previous rect (in the para direction) pending, we'll merge
                            // it back if end of line or new text in the para direction is met
                            // before end of range.
                            pendingBidiSegment = lineStartRect;
                            hasBidiPendingSegment = true;
                            // And start a new segment for this non-para-direction text
                            lineStartRect = curCharRect;
                        }
                        else { // curIsRTL == paraIsRTL
                            // We can go on extending the previous non-para-direction lineStartRect
                            // with coming up para-direction text
                        }
                        lineStartRectIsRTL = curIsRTL;
                    }
                }
            }
            prevCharRect = curCharRect; // still on the line: candidate for end of segment
            if (! go_on)
                break; // we're done
        }
        if (go_on && i > textLen-1) {
            // We completed the for loop naturally (i > textLen-1), all chars were on the same line
            if ( lineIsBidi ) {
                // Be sure we don't miss the last char if we change direction (simpler
                // to extend it here even if possibly not its end, than tracking it)
                lineStartRect.extend(prevCharRect);
            }
            // Advance to next text node
            nodeStartRect = lvRect(); // reset for next node
            nodeStartRectCtx = RECT_CTX_NONE;
            go_on = includeImages ? curPos.nextTextOrImage() : curPos.nextText();
        }
    }
    // Range end reached
    if ( hasBidiPendingSegment ) {
        // We were on a BiDi line, and have a pending segment: in a RTL paragraph,
        // it holds a previous RTL segment, while we were building lineStartRect
        // on a LTR segment.
        // If the LTR segment would continue after rangeEnd, we should not merge
        // them. But if what comes after is RTL, or we are at paragraph end
        // or change line, we can merge them.
        // Look ahead to find a non-space char (we skip spaces as they are not
        // included in rects at boundaries, and they could be in either segments,
        // and it feels they should not have any say in if we merge or not).
        bool merge = true;
        if ( !lineStartRect.isEmpty() ) {
            ldomXPointerEx nextPos = rangeEnd;
            while ( true ) {
                lChar32 c = nextPos.getChar();
                if ( c == 0 || (lGetCharProps(c) & CH_PROP_SPACE) ) { // end of text node or space
                    if ( !nextPos.nextVisibleChar(false) )
                        break; // new paragraph: we can merge
                    continue;
                }
                lvRect nextCharRect;
                int nextCharRectCtx;
                if (nextPos.getRectEx(nextCharRect, true, &nextCharRectCtx)) {
                    bool nextIsRtl = (nextCharRectCtx & RECT_CTX_IS_RTL) != 0;
                    if ( nextIsRtl == lineStartRectIsRTL && nextCharRect.top <= lineStartRect.top ) {
                        // On a same paragraph and on a same line, and what comes after is
                        // in the same direction: we should not merge.
                        merge = false;
                    }
                }
                break;
            }
        }
        if ( merge )
            lineStartRect.extend(pendingBidiSegment);
        else
            rects.add( pendingBidiSegment );
    }
    // Add any lineStartRect not yet added
    if (! lineStartRect.isEmpty()) {
        rects.add( lineStartRect );
    }
}

/// sets range to nearest word bounds, returns true if success
bool ldomXRange::getWordRange( ldomXRange & range, ldomXPointer & p )
{
    ldomNode * node = p.getNode();
    if ( !node->isText() )
        return false;
    int pos = p.getOffset();
    lString32 txt = node->getText();
    if ( pos<0 )
        pos = 0;
    if ( pos>(int)txt.length() )
        pos = txt.length();
    int endpos = pos;
    for (;;) {
        lChar32 ch = txt[endpos];
        if ( ch==0 || ch==' ' )
            break;
        endpos++;
    }
    /*
    // include trailing space
    for (;;) {
        lChar32 ch = txt[endpos];
        if ( ch==0 || ch!=' ' )
            break;
        endpos++;
    }
    */
    for ( ;; ) {
        if ( pos==0 )
            break;
        if ( txt[pos]!=' ' )
            break;
        pos--;
    }
    for ( ;; ) {
        if ( pos==0 )
            break;
        if ( txt[pos-1]==' ' )
            break;
        pos--;
    }
    ldomXRange r( ldomXPointer( node, pos ), ldomXPointer( node, endpos ) );
    range = r;
    return true;
}
#endif

/// returns true if intersects specified line rectangle
bool ldomMarkedRange::intersects( lvRect & rc, lvRect & intersection )
{
    if ( flags < 0x10 ) {
        // This assumes lines (rc) are from full-width LTR paragraphs, and
        // takes some shortcuts when checking intersection (it can be wrong
        // when floats, table cells, or RTL/BiDi text are involved).
        if ( start.y>=rc.bottom )
            return false;
        if ( end.y<rc.top )
            return false;
        intersection = rc;
        if ( start.y>=rc.top && start.y<rc.bottom ) {
            if ( start.x > rc.right )
                return false;
            intersection.left = rc.left > start.x ? rc.left : start.x;
        }
        if ( end.y>=rc.top && end.y<rc.bottom ) {
            if ( end.x < rc.left )
                return false;
            intersection.right = rc.right < end.x ? rc.right : end.x;
        }
        return true;
    }
    else {
        // Don't take any shortcut and check the full intersection
        if ( rc.bottom <= start.y || rc.top >= end.y || rc.right <= start.x || rc.left >= end.x ) {
            return false; // no intersection
        }
        intersection.top = rc.top > start.y ? rc.top : start.y;
        intersection.bottom = rc.bottom < end.y ? rc.bottom : end.y;
        intersection.left = rc.left > start.x ? rc.left : start.x;
        intersection.right = rc.right < end.x ? rc.right : end.x;
        return !intersection.isEmpty();
    }
}

/// create bounded by RC list, with (0,0) coordinates at left top corner
// crop/discard elements outside of rc (or outside of crop_rc instead if provided)
ldomMarkedRangeList::ldomMarkedRangeList( const ldomMarkedRangeList * list, lvRect & rc, lvRect * crop_rc )
{
    if ( !list || list->empty() )
        return;
//    if ( list->get(0)->start.y>rc.bottom )
//        return;
//    if ( list->get( list->length()-1 )->end.y < rc.top )
//        return;
    if ( !crop_rc ) {
        // If no alternate crop_rc provided, crop to the rc anchor
        crop_rc = &rc;
    }
    for ( int i=0; i<list->length(); i++ ) {
        ldomMarkedRange * src = list->get(i);
        if ( src->start.y >= crop_rc->bottom || src->end.y < crop_rc->top )
            continue;
        add( new ldomMarkedRange(
            lvPoint(src->start.x-rc.left, src->start.y-rc.top ),
            lvPoint(src->end.x-rc.left, src->end.y-rc.top ),
            src->flags ) );
    }
}

/// returns nearest common element for start and end points
ldomNode * ldomXRange::getNearestCommonParent()
{
    ldomXPointerEx start(getStart());
    ldomXPointerEx end(getEnd());
    while ( start.getLevel() > end.getLevel() && start.parent() )
        ;
    while ( start.getLevel() < end.getLevel() && end.parent() )
        ;
    /*
    while ( start.getIndex()!=end.getIndex() && start.parent() && end.parent() )
        ;
    if ( start.getNode()==end.getNode() )
        return start.getNode();
    return NULL;
    */
    // This above seems wrong: we could have start and end on the same level,
    // but in different parent nodes, with still the same index among these
    // different parent nodes' children.
    // Best to check for node identity, till we find the same parent,
    // or the root node
    while ( start.getNode()!=end.getNode() && start.parent() && end.parent() )
        ;
    return start.getNode();
}

/// returns HTML (serialized from the DOM, may be different from the source HTML)
/// puts the paths of the linked css files met into the provided lString32Collection cssFiles
lString8 ldomXPointer::getHtml(lString32Collection & cssFiles, lString8 & extra, int wflags)
{
    if ( isNull() )
        return lString8::empty_str;
    ldomNode * startNode = getNode();
    LVStreamRef stream = LVCreateMemoryStream(NULL, 0, false, LVOM_WRITE);
    LVStreamRef extra_stream = LVCreateMemoryStream(NULL, 0, false, LVOM_WRITE);
    writeNodeEx( stream.get(), startNode, cssFiles, extra_stream.get(), wflags );
    int size = stream->GetSize();
    LVArray<char> buf( size+1, '\0' );
    stream->Seek(0, LVSEEK_SET, NULL);
    stream->Read( buf.get(), size, NULL );
    buf[size] = 0;
    lString8 html = lString8( buf.get() );

    size = extra_stream->GetSize();
    if ( size > 0 ) {
        LVArray<char> exbuf( size+1, '\0' );
        extra_stream->Seek(0, LVSEEK_SET, NULL);
        extra_stream->Read( exbuf.get(), size, NULL );
        exbuf[size] = 0;
        extra = lString8( exbuf.get() );
    }
    return html;
}

/// returns HTML (serialized from the DOM, may be different from the source HTML)
/// puts the paths of the linked css files met into the provided lString32Collection cssFiles
lString8 ldomXRange::getHtml(lString32Collection & cssFiles, lString8 & extra, int wflags, bool fromRootNode)
{
    if ( isNull() )
        return lString8::empty_str;
    sort();
    ldomNode * startNode;
    if (fromRootNode) {
        startNode = getStart().getNode()->getDocument()->getRootNode();
        if (startNode->getChildCount() == 1) // start HTML with first child (<body>)
            startNode = startNode->getFirstChild();
    }
    else {
        // We need to start from the nearest common parent, to get balanced HTML
        startNode = getNearestCommonParent();
    }
    LVStreamRef stream = LVCreateMemoryStream(NULL, 0, false, LVOM_WRITE);
    LVStreamRef extra_stream = LVCreateMemoryStream(NULL, 0, false, LVOM_WRITE);
    writeNodeEx( stream.get(), startNode, cssFiles, extra_stream.get(), wflags, getStart(), getEnd() );
    int size = stream->GetSize();
    LVArray<char> buf( size+1, '\0' );
    stream->Seek(0, LVSEEK_SET, NULL);
    stream->Read( buf.get(), size, NULL );
    buf[size] = 0;
    lString8 html = lString8( buf.get() );

    size = extra_stream->GetSize();
    if ( size > 0 ) {
        LVArray<char> exbuf( size+1, '\0' );
        extra_stream->Seek(0, LVSEEK_SET, NULL);
        extra_stream->Read( exbuf.get(), size, NULL );
        exbuf[size] = 0;
        extra = lString8( exbuf.get() );
    }
    return html;
}

/// searches path for element with specific id, returns level at which element is founs, 0 if not found
int ldomXPointerEx::findElementInPath( lUInt16 id )
{
    if ( !ensureElement() )
        return 0;
    ldomNode * e = getNode();
    for ( ; e!=NULL; e = e->getParentNode() ) {
        if ( e->getNodeId()==id ) {
            return e->getNodeLevel();
        }
    }
    return 0;
}

bool ldomXPointerEx::ensureFinal()
{
    if ( !ensureElement() )
        return false;
    int cnt = 0;
    int foundCnt = -1;
    ldomNode * e = getNode();
    for ( ; e!=NULL; e = e->getParentNode() ) {
        if ( e->getRendMethod() == erm_final ) {
            foundCnt = cnt;
        }
        cnt++;
    }
    if ( foundCnt<0 )
        return false;
    for ( int i=0; i<foundCnt; i++ )
        parent();
    // curent node is final formatted element (e.g. paragraph)
    return true;
}

/// ensure that current node is element (move to parent, if not - from text node to element)
bool ldomXPointerEx::ensureElement()
{
    ldomNode * node = getNode();
    if ( !node )
        return false;
    if ( node->isText()) {
        if (!parent())
            return false;
        node = getNode();
    }
    if ( !node || !node->isElement() )
        return false;
    return true;
}

/// move to first child of current node
bool ldomXPointerEx::firstChild()
{
    return child(0);
}

/// move to last child of current node
bool ldomXPointerEx::lastChild()
{
    int count = getNode()->getChildCount();
    if ( count <=0 )
        return false;
    return child( count - 1 );
}

/// move to first element child of current node
bool ldomXPointerEx::firstElementChild()
{
    ldomNode * node = getNode();
    int count = node->getChildCount();
    for ( int i=0; i<count; i++ ) {
        if ( node->getChildNode( i )->isElement() )
            return child( i );
    }
    return false;
}

/// move to last element child of current node
bool ldomXPointerEx::lastElementChild()
{
    ldomNode * node = getNode();
    int count = node->getChildCount();
    for ( int i=count-1; i>=0; i-- ) {
        if ( node->getChildNode( i )->isElement() )
            return child( i );
    }
    return false;
}

/// forward iteration by elements of DOM three
bool ldomXPointerEx::nextElement()
{
    if ( !ensureElement() )
        return false;
    if ( firstElementChild() )
        return true;
    for (;;) {
        if ( nextSiblingElement() )
            return true;
        if ( !parent() )
            return false;
    }
}

/// returns true if current node is visible element with render method == erm_final
bool ldomXPointerEx::isVisibleFinal()
{
    if ( !isElement() )
        return false;
    int cnt = 0;
    int foundCnt = -1;
    ldomNode * e = getNode();
    for ( ; e!=NULL; e = e->getParentNode() ) {
        switch ( e->getRendMethod() ) {
        case erm_final:
            foundCnt = cnt;
            break;
        case erm_invisible:
            foundCnt = -1;
            break;
        default:
            break;
        }
        cnt++;
    }
    if ( foundCnt != 0 )
        return false;
    // curent node is visible final formatted element (e.g. paragraph)
    return true;
}

/// move to next visible text node
bool ldomXPointerEx::nextVisibleText( bool thisBlockOnly )
{
    ldomXPointerEx backup;
    if ( thisBlockOnly )
        backup = *this;
    while ( nextText(thisBlockOnly) ) {
        if ( isVisible() )
            return true;
    }
    if ( thisBlockOnly )
        *this = backup;
    return false;
}

/// returns true if current node is visible element or text
bool ldomXPointerEx::isVisible()
{
    ldomNode * p;
    ldomNode * node = getNode();
    if ( node && node->isText() )
        p = node->getParentNode();
    else
        p = node;
    while ( p ) {
        if ( p->getRendMethod() == erm_invisible )
            return false;
        /* This would feel needed now that we added support for visibility:hidden.
         * But it may have side effects that I don't want to investigate.
         * Let's say that hidden (not visible) does not mean it should not be
         * audible, searchable and selectable; if it's hidden, we should be
         * allowed to find it :)
        if ( p->getStyle()->visibility >= css_v_hidden )
            return false;
        */
        p = p->getParentNode();
    }
    return true;
}

/// move to next text node
bool ldomXPointerEx::nextTextOrImage( bool thisBlockOnly )
{
    ldomNode * block = NULL;
    if ( thisBlockOnly )
        block = getThisBlockNode();
    setOffset( 0 );
    while ( firstChild() ) {
        if ( isText() || isImage() )
            return (!thisBlockOnly || getThisBlockNode()==block);
    }
    for (;;) {
        while ( nextSibling() ) {
            if ( isText() || isImage() )
                return (!thisBlockOnly || getThisBlockNode()==block);
            while ( firstChild() ) {
                if ( isText() || isImage() )
                    return (!thisBlockOnly || getThisBlockNode()==block);
            }
        }
        if ( !parent() )
            return false;
    }
}

/// move to next text node
bool ldomXPointerEx::nextText( bool thisBlockOnly )
{
    ldomNode * block = NULL;
    if ( thisBlockOnly )
        block = getThisBlockNode();
    setOffset( 0 );
    while ( firstChild() ) {
        if ( isText() )
            return (!thisBlockOnly || getThisBlockNode()==block);
    }
    for (;;) {
        while ( nextSibling() ) {
            if ( isText() )
                return (!thisBlockOnly || getThisBlockNode()==block);
            while ( firstChild() ) {
                if ( isText() )
                    return (!thisBlockOnly || getThisBlockNode()==block);
            }
        }
        if ( !parent() )
            return false;
    }
}

/// move to previous text node
bool ldomXPointerEx::prevText( bool thisBlockOnly )
{
    ldomNode * block = NULL;
    if ( thisBlockOnly )
        block = getThisBlockNode();
    setOffset( 0 );
    for (;;) {
        while ( prevSibling() ) {
            if ( isText() )
                return  (!thisBlockOnly || getThisBlockNode()==block);
            while ( lastChild() ) {
                if ( isText() )
                    return (!thisBlockOnly || getThisBlockNode()==block);
            }
        }
        if ( !parent() )
            return false;
    }
}

/// move to previous visible text node
bool ldomXPointerEx::prevVisibleText( bool thisBlockOnly )
{
    ldomXPointerEx backup;
    if ( thisBlockOnly )
        backup = *this;
    while ( prevText( thisBlockOnly ) )
        if ( isVisible() )
            return true;
    if ( thisBlockOnly )
        *this = backup;
    return false;
}

/// move to previous visible char
bool ldomXPointerEx::prevVisibleChar( bool thisBlockOnly )
{
    if ( isNull() )
        return false;
    if ( !isText() || !isVisible() || _data->getOffset()==0 ) {
        // move to previous text
        if ( !prevVisibleText(thisBlockOnly) )
            return false;
        ldomNode * node = getNode();
        lString32 text = node->getText();
        int textLen = text.length();
        _data->setOffset( textLen );
    }
    _data->addOffset(-1);
    return true;
}

/// move to next visible char
bool ldomXPointerEx::nextVisibleChar( bool thisBlockOnly )
{
    if ( isNull() )
        return false;
    if ( !isText() || !isVisible() ) {
        // move to next text
        if ( !nextVisibleText(thisBlockOnly) )
            return false;
        _data->setOffset( 0 );
        return true;
    }
    ldomNode * node = getNode();
    lString32 text = node->getText();
    int textLen = text.length();
    if ( _data->getOffset() == textLen ) {
        // move to next text
        if ( !nextVisibleText(thisBlockOnly) )
            return false;
        _data->setOffset( 0 );
        return true;
    }
    _data->addOffset(1);
    return true;
}

// TODO: implement better behavior
inline bool IsUnicodeSpace( lChar32 ch )
{
    //return ch==' ';
    switch ((unsigned short)ch) {
        case 0x0020:        // SPACE
        case 0x00A0:        // NO-BREAK SPACE
        case 0x2000:        // EN QUAD
        case 0x2001:        // EM QUAD
        case 0x2002:        // EN SPACE
        case 0x2003:        // EM SPACE
        case 0x2004:        // THREE-PER-EM SPACE
        case 0x2005:        // FOUR-PER-EM SPACE
        case 0x202F:        // NARROW NO-BREAK SPACE
        case 0x3000:        // IDEOGRAPHIC SPACE
            return true;
    }
    return false;
}

// TODO: implement better behavior
inline bool IsUnicodeSpaceOrNull( lChar32 ch )
{
    return ch==0 || IsUnicodeSpace(ch);
}

inline bool IsStandaloneWord( lChar32 ch ) {
    return lStr_isCJK(ch) || (lGetCharProps(ch) & CH_PROP_SIGN);
}

// Note:
//  ALL calls to IsUnicodeSpace and IsUnicodeSpaceOrNull (and to now
//  removed IsWordSeparator) and to IsStandaloneWord in the *VisibleWord*
//  functions below have been updated to use IsWordChar and IsWordBoundary.
//  The *Sentence* and *VisibleWord*InSentence* (used for TTS in CoolReader)
//  functions have not beed modified.

inline bool IsWordChar( lChar32 ch )
{
    // Include alpha, diacritic (assuming that they follow an alpha) and digits (multiple
    // of them can make a word), but also sign/symbols (which each makes a word)
    return (lGetCharProps(ch) & (CH_PROP_ALPHA|CH_PROP_MODIFIER|CH_PROP_HYPHEN|CH_PROP_DIGIT|CH_PROP_SIGN));
}
inline bool IsWordBoundary( lChar32 ch )
{
    // Include spaces, punctuations, but also CJK and sign/symbols (which themselves
    // are a boundary of the single-char word they are).
    // (A non-CJK alpha might be a word boundary, but it becomes one only when near one of
    // the word boundary we are catching here.)
    return !(lGetCharProps(ch) & (CH_PROP_ALPHA|CH_PROP_MODIFIER|CH_PROP_HYPHEN|CH_PROP_DIGIT)) || lStr_isCJK(ch);
}

bool ldomXPointerEx::isVisibleWordChar() {
    if ( isNull() )
        return false;
    if ( !isText() || !isVisible() )
        return false;
    ldomNode * node = getNode();
    lString32 text = node->getText();
    return IsWordChar(text[_data->getOffset()]);
}

/// Note about the following (prev|next)VisibleWord(Start|End) functions:
// The way they are currently used, these function names are to be
// read as: move to previous "visible word start",
// NOT as: move to "previous visible word"'s start!
// If we are inside a word: move to this word's start.
// If we are already at a word start: move to previous word start.

/// move to previous visible-word-start
bool ldomXPointerEx::prevVisibleWordStart( bool thisBlockOnly )
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    bool moved = false;
    for ( ;; ) {
        if ( !isText() || !isVisible() || _data->getOffset()==0 ) {
            // move to previous text
            if ( !prevVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            int textLen = text.length();
            _data->setOffset( textLen );
            moved = true;
        } else {
            node = getNode();
            text = node->getText();
        }

        while ( _data->getOffset() >= 0 ) {
            if ( moved && IsWordChar(text[_data->getOffset()]) ) {
                // Only if we have previously moved (and so skipped char at original
                // position if it was already a word start)
                if ( _data->getOffset() == 0 ) {
                    // start of text node makes this word char a word start
                    return true;
                }
                if ( IsWordBoundary(text[_data->getOffset()]) ) {
                    // this word char is a CJK or symbol: it is its own single char word's start
                    return true;
                }
                if ( IsWordBoundary(text[_data->getOffset()-1]) ) {
                    // previous char is CJK/symbol/punct, and makes this word char a word start
                    return true;
                }
            }
            if ( _data->getOffset() == 0 ) {
                // No word char met: go check previous text node
                break;
            }
            _data->addOffset(-1);
            moved = true;
        }
    }
}

/// move to previous visible-word-end
bool ldomXPointerEx::prevVisibleWordEnd( bool thisBlockOnly )
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    bool moved = false;
    for ( ;; ) {
        if ( !isText() || !isVisible() || _data->getOffset()==0 ) {
            // move to previous text
            if ( !prevVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            int textLen = text.length();
            _data->setOffset( textLen );
            moved = true;
        } else {
            node = getNode();
            text = node->getText();
        }

        // Note: end/right offset is excluding, so it's the previous char that
        // we expect to be a word end
        // We will stop with the offset on the char after such a word end
        // (the returned offset can't be 0).
        while ( _data->getOffset() > 0 ) {
            if ( moved && IsWordChar(text[_data->getOffset()-1]) ) {
                // Only if we have previously moved (and so skipped char at original
                // position if it was already a word end)
                if ( IsWordBoundary(text[_data->getOffset()]) ) {
                    // current char is CJK/symbol/punct, and makes the previous word char a word end
                    return true;
                }
                if ( IsWordBoundary(text[_data->getOffset()-1]) ) {
                    // previous word char is a CJK or symbol: it is its own single char word's end
                    return true;
                }
            }
            _data->addOffset(-1);
            moved = true;
        }
        // We leave with offset=0 (which can't be a word end):
        // go check previous text node
    }
}

/// move to next visible-word-start
bool ldomXPointerEx::nextVisibleWordStart( bool thisBlockOnly )
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    int textLen = 0;
    bool moved = false;
    for ( ;; ) {
        if ( !isText() || !isVisible() ) {
            // move to previous text
            if ( !nextVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            textLen = text.length();
            _data->setOffset( 0 );
            moved = true;
        } else {
            for (;;) {
                node = getNode();
                text = node->getText();
                textLen = text.length();
                if ( _data->getOffset() < textLen )
                    break;
                if ( !nextVisibleText(thisBlockOnly) )
                    return false;
                _data->setOffset( 0 );
                moved = true;
            }
        }

        // The end of a text node can't be a word start
        // (the returned offset can't be textLen).
        while ( _data->getOffset() < textLen ) {
            if ( moved && IsWordChar(text[_data->getOffset()]) ) {
                // Only if we have previously moved (and so skipped char at original
                // position if it was already a word start)
                if ( _data->getOffset() == 0 ) {
                    // start of text node (so, a new text node, as we have moved) makes
                    // this word char a word start
                    return true;
                }
                if ( IsWordBoundary(text[_data->getOffset()]) ) {
                    // this word char is a CJK or symbol: it is its own single char word's start
                    return true;
                }
                if ( IsWordBoundary(text[_data->getOffset()-1]) ) {
                    // previous char is CJK/symbol/punct, and makes this word char a word start
                    return true;
                }
            }
            _data->addOffset(1);
            moved = true;
        }
        // We leave with offset=textLen (which can't be a word start):
        // go check next text node
    }
}

/// move to next visible-word-end
bool ldomXPointerEx::nextVisibleWordEnd( bool thisBlockOnly )
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    int textLen = 0;
    bool moved = false;
    for ( ;; ) {
        if ( !isText() || !isVisible() ) {
            // move to previous text
            if ( !nextVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            textLen = text.length();
            _data->setOffset( 0 );
            moved = true;
        } else {
            for (;;) {
                node = getNode();
                text = node->getText();
                textLen = text.length();
                if ( _data->getOffset() < textLen )
                    break;
                if ( !nextVisibleText(thisBlockOnly) )
                    return false;
                _data->setOffset( 0 );
                moved = true;
            }
        }

        // Note: end/right offset is excluding, so it's the previous char that
        // we expect to be a word end
        // We will stop with the offset on the char after such a word end
        // (the returned offset can't be 0).
        while ( _data->getOffset() <= textLen ) {
            if ( moved && _data->getOffset() > 0 && IsWordChar(text[_data->getOffset()-1]) ) {
                if ( _data->getOffset() == textLen ) {
                    // end of text node makes this word char a word end
                    return true;
                }
                if ( IsWordBoundary(text[_data->getOffset()]) ) {
                    // current char is CJK/symbol/punct, and makes the previous word char a word end
                    return true;
                }
                if ( IsWordBoundary(text[_data->getOffset()-1]) ) {
                    // previous word char is a CJK or symbol: it is its own single char word's end
                    return true;
                }
            }
            _data->addOffset(1);
            moved = true;
        }
        // We leave with offset=textLen and no word char found:
        // go check next text node
    }
}

/// move to previous visible word beginning (in sentence)
bool ldomXPointerEx::prevVisibleWordStartInSentence(bool thisBlockOnly)
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    for ( ;; ) {
        if ( !isText() || !isVisible() || _data->getOffset()==0 ) {
            // move to previous text
            if ( !prevVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            int textLen = text.length();
            _data->setOffset( textLen );
        } else {
            node = getNode();
            text = node->getText();
        }
        bool foundNonSpace = false;
        while ( _data->getOffset() > 0 && IsUnicodeSpace(text[_data->getOffset()-1]) )
            _data->addOffset(-1); // skip preceeding space if any (we were on a visible word start)
        while ( _data->getOffset()>0 ) {
            if ( IsUnicodeSpace(text[ _data->getOffset()-1 ]) )
                break;
            foundNonSpace = true;
            _data->addOffset(-1);
            if ( IsStandaloneWord( text[_data->getOffset()] ) ) // CJK char
                break;
        }
        if ( foundNonSpace )
            return true;
    }
}

/// move to next visible word beginning (in sentence)
bool ldomXPointerEx::nextVisibleWordStartInSentence(bool thisBlockOnly)
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    int textLen = 0;
    bool moved = false;
    for ( ;; ) {
        if ( !isText() || !isVisible() ) {
            // move to next text
            if ( !nextVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            textLen = text.length();
            _data->setOffset( 0 );
            moved = true;
        } else {
            for (;;) {
                node = getNode();
                text = node->getText();
                textLen = text.length();
                if ( _data->getOffset() < textLen )
                    break;
                if ( !nextVisibleText(thisBlockOnly) )
                    return false;
                _data->setOffset( 0 );
                moved = true;
            }
        }
        // skip spaces
        while ( _data->getOffset()<textLen && IsUnicodeSpace(text[ _data->getOffset() ]) ) {
            _data->addOffset(1);
            moved = true;
        }
        if ( moved && _data->getOffset()<textLen )
            return true;
        // skip non-spaces
        while ( _data->getOffset()<textLen ) {
            if ( IsUnicodeSpace(text[ _data->getOffset() ]) )
                break;
            if ( moved && IsStandaloneWord( text[_data->getOffset()] ) ) // We moved to a CJK char
                return true;
            moved = true;
            _data->addOffset(1);
        }
        // skip spaces
        while ( _data->getOffset()<textLen && IsUnicodeSpace(text[ _data->getOffset() ]) ) {
            _data->addOffset(1);
            moved = true;
        }
        if ( moved && _data->getOffset()<textLen )
            return true;
    }
}

/// move to end of current word
bool ldomXPointerEx::thisVisibleWordEndInSentence()
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    int textLen = 0;
    bool moved = false;
    if ( !isText() || !isVisible() )
        return false;
    node = getNode();
    text = node->getText();
    textLen = text.length();
    if ( _data->getOffset() >= textLen )
        return false;
    // skip spaces
    while ( _data->getOffset()<textLen && IsUnicodeSpace(text[ _data->getOffset() ]) ) {
        _data->addOffset(1);
        //moved = true;
    }
    // skip non-spaces
    while ( _data->getOffset()<textLen ) {
        if ( IsUnicodeSpace(text[ _data->getOffset() ]) )
            break;
        moved = true;
        _data->addOffset(1);
    }
    return moved;
}

/// move to next visible word end (in sentence)
bool ldomXPointerEx::nextVisibleWordEndInSentence(bool thisBlockOnly)
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    int textLen = 0;
    //bool moved = false;
    for ( ;; ) {
        if ( !isText() || !isVisible() ) {
            // move to previous text
            if ( !nextVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            textLen = text.length();
            _data->setOffset( 0 );
            //moved = true;
        } else {
            for (;;) {
                node = getNode();
                text = node->getText();
                textLen = text.length();
                if ( _data->getOffset() < textLen )
                    break;
                if ( !nextVisibleText(thisBlockOnly) )
                    return false;
                _data->setOffset( 0 );
            }
        }
        bool nonSpaceFound = false;
        // skip non-spaces
        while ( _data->getOffset()<textLen ) {
            if ( IsUnicodeSpace(text[ _data->getOffset() ]) )
                break;
            nonSpaceFound = true;
            _data->addOffset(1);
            if ( IsStandaloneWord( text[_data->getOffset()] ) ) // We moved to a CJK char
                return true;
        }
        if ( nonSpaceFound )
            return true;
        // skip spaces
        while ( _data->getOffset()<textLen && IsUnicodeSpace(text[ _data->getOffset() ]) ) {
            _data->addOffset(1);
            //moved = true;
        }
        // skip non-spaces
        while ( _data->getOffset()<textLen ) {
            if ( IsUnicodeSpace(text[ _data->getOffset() ]) )
                break;
            nonSpaceFound = true;
            _data->addOffset(1);
            if ( IsStandaloneWord( text[_data->getOffset()] ) ) // We moved to a CJK char
                return true;
        }
        if ( nonSpaceFound )
            return true;
    }
}

/// move to previous visible word end (in sentence)
bool ldomXPointerEx::prevVisibleWordEndInSentence(bool thisBlockOnly)
{
    if ( isNull() )
        return false;
    ldomNode * node = NULL;
    lString32 text;
    bool moved = false;
    for ( ;; ) {
        if ( !isText() || !isVisible() || _data->getOffset()==0 ) {
            // move to previous text
            if ( !prevVisibleText(thisBlockOnly) )
                return false;
            node = getNode();
            text = node->getText();
            int textLen = text.length();
            _data->setOffset( textLen );
            moved = true;
        } else {
            node = getNode();
            text = node->getText();
        }
        // skip spaces
        while ( _data->getOffset() > 0 && IsUnicodeSpace(text[_data->getOffset()-1]) ) {
            _data->addOffset(-1);
            moved = true;
        }
        if ( moved && _data->getOffset()>0 )
            return true; // found!
        // skip non-spaces
        while ( _data->getOffset()>0 ) {
            if ( IsUnicodeSpace(text[ _data->getOffset()-1 ]) )
                break;
            if ( moved && IsStandaloneWord( text[_data->getOffset()] ) ) // We moved to a CJK char
                return true;
            moved = true;
            _data->addOffset(-1);
        }
        // skip spaces
        while ( _data->getOffset() > 0 && IsUnicodeSpace(text[_data->getOffset()-1]) ) {
            _data->addOffset(-1);
            moved = true;
        }
        if ( moved && _data->getOffset()>0 )
            return true; // found!
    }
}

/// returns true if current position is visible word beginning
bool ldomXPointerEx::isVisibleWordStart()
{
   if ( isNull() )
        return false;
    if ( !isText() || !isVisible() )
        return false;
    ldomNode * node = getNode();
    lString32 text = node->getText();
    int textLen = text.length();
    int i = _data->getOffset();
    // We're actually testing the boundary between the char at i-1 and
    // the char at i. So, we return true when [i] is the first letter
    // of a word.
    lChar32 currCh = i<textLen ? text[i] : 0;
    lChar32 prevCh = i<=textLen && i>0 ? text[i-1] : 0;
    if ( IsWordChar(currCh) && (IsWordBoundary(currCh) || IsWordBoundary(prevCh)) )
        return true;
    return false;
 }

/// returns true if current position is visible word end
bool ldomXPointerEx::isVisibleWordEnd()
{
    if ( isNull() )
        return false;
    if ( !isText() || !isVisible() )
        return false;
    ldomNode * node = getNode();
    lString32 text = node->getText();
    int textLen = text.length();
    int i = _data->getOffset();
    // We're actually testing the boundary between the char at i-1 and
    // the char at i. So, we return true when [i-1] is the last letter
    // of a word.
    lChar32 currCh = i>0 ? text[i-1] : 0;
    lChar32 nextCh = i<textLen ? text[i] : 0;
    if ( IsWordChar(currCh) && (IsWordBoundary(currCh) || IsWordBoundary(nextCh)) )
        return true;
    return false;
}

/// returns block owner node of current node (or current node if it's block)
ldomNode * ldomXPointerEx::getThisBlockNode()
{
    if ( isNull() )
        return NULL;
    ldomNode * node = getNode();
    if ( node->isText() )
        node = node->getParentNode();
    for (;;) {
        if ( !node )
            return NULL;
        lvdom_element_render_method rm = node->getRendMethod();
        switch ( rm ) {
        case erm_block:
        case erm_final:
        case erm_table:
        case erm_table_row_group:
        case erm_table_row:
            return node;
        default:
            break; // ignore
        }
        node = node->getParentNode();
    }
}

/// returns true if points to last visible text inside block element
bool ldomXPointerEx::isLastVisibleTextInBlock()
{
    if ( !isText() )
        return false;
    ldomXPointerEx pos(*this);
    return !pos.nextVisibleText(true);
}

/// returns true if points to first visible text inside block element
bool ldomXPointerEx::isFirstVisibleTextInBlock()
{
    if ( !isText() )
        return false;
    ldomXPointerEx pos(*this);
    return !pos.prevVisibleText(true);
}

// sentence navigation

/// returns true if points to beginning of sentence
bool ldomXPointerEx::isSentenceStart()
{
    if ( isNull() )
        return false;
    if ( !isText() || !isVisible() )
        return false;
    ldomNode * node = getNode();
    lString32 text = node->getText();
    int textLen = text.length();
    int i = _data->getOffset();
    lChar32 currCh = i<textLen ? text[i] : 0;
    lChar32 prevCh = i>0 ? text[i-1] : 0;
    lChar32 prevPrevNonSpace = 0;
    lChar32 prevNonSpace = 0;
    int prevNonSpace_i = -1;
    for ( ;i>0; i-- ) {
        lChar32 ch = text[i-1];
        if ( !IsUnicodeSpace(ch) ) {
            prevNonSpace = ch;
            prevNonSpace_i = i - 1;
            break;
        }
    }
    if (prevNonSpace) {
        for (i = prevNonSpace_i; i>0; i-- ) {
            lChar32 ch = text[i-1];
            if ( !IsUnicodeSpace(ch) ) {
                prevPrevNonSpace = ch;
                break;
            }
        }
    }
    if ( !prevNonSpace ) {
        ldomXPointerEx pos(*this);
        while ( !prevNonSpace && pos.prevVisibleText(true) ) {
            lString32 prevText = pos.getText();
            for ( int j=prevText.length()-1; j>=0; j-- ) {
                lChar32 ch = prevText[j];
                if ( !IsUnicodeSpace(ch) ) {
                    prevNonSpace = ch;
                    for (int k = j; k > 0; k--) {
                        ch = prevText[k-1];
                        if (!IsUnicodeSpace(ch)) {
                            prevPrevNonSpace = ch;
                            break;
                        }
                    }
                    break;
                }
            }
        }
    }

    // skip separated separator.
    if (1 == textLen) {
        switch (currCh) {
            case '.':
            case '?':
            case '!':
            case U'\x2026': // horizontal ellipsis
                return false;
        }
    }

    if ( !IsUnicodeSpace(currCh) && IsUnicodeSpaceOrNull(prevCh) ) {
        switch (prevNonSpace) {
        case 0:
        case '.':
        case '?':
        case '!':
        case U'\x2026': // horizontal ellipsis
            return true;
        case '"':       // QUOTATION MARK
        case U'\x201d': // RIGHT DOUBLE QUOTATION MARK
            switch (prevPrevNonSpace) {
            case '.':
            case '?':
            case '!':
            case U'\x2026': // horizontal ellipsis
                return true;
            }
            break;
        default:
            return false;
        }
    }
    return false;
}

/// returns true if points to end of sentence
bool ldomXPointerEx::isSentenceEnd()
{
    if ( isNull() )
        return false;
    if ( !isText() || !isVisible() )
        return false;
    ldomNode * node = getNode();
    lString32 text = node->getText();
    int textLen = text.length();
    int i = _data->getOffset();
    lChar32 currCh = i<textLen ? text[i] : 0;
    lChar32 prevCh = i>0 ? text[i-1] : 0;
    lChar32 prevPrevCh = i>1 ? text[i-2] : 0;
    if ( IsUnicodeSpaceOrNull(currCh) ) {
        switch (prevCh) {
        case 0:
        case '.':
        case '?':
        case '!':
        case U'\x2026': // horizontal ellipsis
            return true;
        case '"':
        case U'\x201d': // RIGHT DOUBLE QUOTATION MARK
            switch (prevPrevCh) {
            case '.':
            case '?':
            case '!':
            case U'\x2026': // horizontal ellipsis
                return true;
            }
            break;
        default:
            break;
        }
    }
    // word is not ended with . ! ?
    // check whether it's last word of block
    ldomXPointerEx pos(*this);
    return !pos.nextVisibleWordStartInSentence(false);
    //return !pos.thisVisibleWordEndInSentence();
}

/// move to beginning of current visible text sentence
bool ldomXPointerEx::thisSentenceStart()
{
    if ( isNull() )
        return false;
    if ( !isText() && !nextVisibleText() && !prevVisibleText() )
        return false;
    for (;;) {
        if ( isSentenceStart() )
            return true;
        if ( !prevVisibleWordStartInSentence(true) )
            return false;
    }
}

/// move to end of current visible text sentence
bool ldomXPointerEx::thisSentenceEnd()
{
    if ( isNull() )
        return false;
    if ( !isText() && !nextVisibleText() && !prevVisibleText() )
        return false;
    for (;;) {
        if ( isSentenceEnd() )
            return true;
        if ( !nextVisibleWordEndInSentence(true) )
            return false;
    }
}

/// move to beginning of next visible text sentence
bool ldomXPointerEx::nextSentenceStart()
{
    if ( !isSentenceStart() && !thisSentenceEnd() )
        return false;
    for (;;) {
        if ( !nextVisibleWordStartInSentence(false) )
            return false;
        if ( isSentenceStart() )
            return true;
    }
}

/// move to beginning of prev visible text sentence
bool ldomXPointerEx::prevSentenceStart()
{
    if ( !thisSentenceStart() )
        return false;
    for (;;) {
        if ( !prevVisibleWordStartInSentence(false) )
            return false;
        if ( isSentenceStart() )
            return true;
    }
}

/// move to end of next visible text sentence
bool ldomXPointerEx::nextSentenceEnd()
{
    if ( !nextSentenceStart() )
        return false;
    return thisSentenceEnd();
}

/// move to end of next visible text sentence
bool ldomXPointerEx::prevSentenceEnd()
{
    if ( !thisSentenceStart() )
        return false;
    for (;;) {
        if ( !prevVisibleWordEndInSentence(false) )
            return false;
        if ( isSentenceEnd() )
            return true;
    }
}

/// if start is after end, swap start and end
void ldomXRange::sort()
{
    if ( _start.isNull() || _end.isNull() )
        return;
    if ( _start.compare(_end) > 0 ) {
        ldomXPointer p1( _start );
        ldomXPointer p2( _end );
        _start = p2;
        _end = p1;
    }
}

/// backward iteration by elements of DOM three
bool ldomXPointerEx::prevElement()
{
    if ( !ensureElement() )
        return false;
    for (;;) {
        if ( prevSiblingElement() ) {
            while ( lastElementChild() )
                ;
            return true;
        }
        if ( !parent() )
            return false;
        return true;
    }
}

/// move to next final visible node (~paragraph)
bool ldomXPointerEx::nextVisibleFinal()
{
    for ( ;; ) {
        if ( !nextElement() )
            return false;
        if ( isVisibleFinal() )
            return true;
    }
}

/// move to previous final visible node (~paragraph)
bool ldomXPointerEx::prevVisibleFinal()
{
    for ( ;; ) {
        if ( !prevElement() )
            return false;
        if ( isVisibleFinal() )
            return true;
    }
}

/// run callback for each node in range
void ldomXRange::forEach( ldomNodeCallback * callback )
{
    if ( isNull() )
        return;
    ldomXRange pos( _start, _end, 0 );
    bool allowGoRecurse = true;
    while ( !pos._start.isNull() && pos._start.compare( _end ) < 0 ) {
        // do something
        ldomNode * node = pos._start.getNode();
        //lString32 path = pos._start.toString();
        //CRLog::trace( "%s", UnicodeToUtf8(path).c_str() );
        if ( node->isElement() ) {
            allowGoRecurse = callback->onElement( &pos.getStart() );
        } else if ( node->isText() ) {
            lString32 txt = node->getText();
            pos._end = pos._start;
            pos._start.setOffset( 0 );
            pos._end.setOffset( txt.length() );
            if ( _start.getNode() == node ) {
                pos._start.setOffset( _start.getOffset() );
            }
            if ( _end.getNode() == node && pos._end.getOffset() > _end.getOffset()) {
                pos._end.setOffset( _end.getOffset() );
            }
            callback->onText( &pos );
            allowGoRecurse = false;
        }
        // move to next item
        bool stop = false;
        if ( !allowGoRecurse || !pos._start.child(0) ) {
             while ( !pos._start.nextSibling() ) {
                if ( !pos._start.parent() ) {
                    stop = true;
                    break;
                }
            }
        }
        if ( stop )
            break;
    }
}

class ldomWordsCollector : public ldomNodeCallback {
    LVArray<ldomWord> & _list;
	ldomWordsCollector & operator = (ldomWordsCollector&) {
		// no assignment
        return *this;
    }
public:
    ldomWordsCollector( LVArray<ldomWord> & list )
        : _list( list )
    {
    }
    /// called for each found text fragment in range
    virtual void onText( ldomXRange * nodeRange )
    {
        ldomNode * node = nodeRange->getStart().getNode();
        lString32 text = node->getText();
        int len = text.length();
        int end = nodeRange->getEnd().getOffset();
        if ( len>end )
            len = end;
        int beginOfWord = -1;
        for ( int i=nodeRange->getStart().getOffset(); i < len; i++ ) {
            // We follow the same logic as the prev/nextVisibleWordStart/End() functions,
            // and do as IsWordChar()/IsWordBoundary() that they use.
            lUInt16 props = lGetCharProps(text[i]);
            bool is_word_char = props & (CH_PROP_ALPHA|CH_PROP_MODIFIER|CH_PROP_HYPHEN|CH_PROP_DIGIT|CH_PROP_SIGN);
            bool is_word_boundary = !(props & (CH_PROP_ALPHA|CH_PROP_MODIFIER|CH_PROP_HYPHEN|CH_PROP_DIGIT))
                                    || lStr_isCJK(text[i]);
            if ( is_word_boundary && beginOfWord>=0) {
                // space, punctuation, sign, cjk... do end previous word
                _list.add( ldomWord( node, beginOfWord, i ) );
                beginOfWord = -1;
            }
            if ( is_word_char ) {
                if ( is_word_boundary ) {
                    // A CJK char or a sign makes its own word
                    _list.add( ldomWord( node, i, i+1 ) );
                }
                else {
                    // Consecutive alpha/diacritic/softhyphens/digits will make a word
                    if ( beginOfWord<0 ) {
                        beginOfWord = i;
                    }
                }
            }
        }
        if ( beginOfWord>=0 ) {
            _list.add( ldomWord( node, beginOfWord, len ) );
        }
    }
    /// called for each found node in range
    virtual bool onElement( ldomXPointerEx * ptr )
    {
        ldomNode * elem = ptr->getNode();
        if ( elem->getRendMethod()==erm_invisible )
            return false;
        return true;
    }
};

/// get all words from specified range
void ldomXRange::getRangeWords( LVArray<ldomWord> & list )
{
    ldomWordsCollector collector( list );
    forEach( &collector );
}

/// adds all visible words from range, returns number of added words
int ldomWordExList::addRangeWords( ldomXRange & range, bool /*trimPunctuation*/ ) {
    LVArray<ldomWord> list;
    range.getRangeWords( list );
    for ( int i=0; i<list.length(); i++ )
        add( new ldomWordEx(list[i]) );
    init();
    return list.length();
}

lvPoint ldomMarkedRange::getMiddlePoint() {
    if ( start.y==end.y ) {
        return lvPoint( ((start.x + end.x)>>1), start.y );
    } else {
        return start;
    }
}

/// returns distance (dx+dy) from specified point to middle point
int ldomMarkedRange::calcDistance( int x, int y, MoveDirection dir ) {
    lvPoint middle = getMiddlePoint();
    int dx = middle.x - x;
    int dy = middle.y - y;
    if ( dx<0 ) dx = -dx;
    if ( dy<0 ) dy = -dy;
    switch (dir) {
    case DIR_LEFT:
    case DIR_RIGHT:
        return dx + dy;
    case DIR_UP:
    case DIR_DOWN:
        return dx + dy*100;
    case DIR_ANY:
        return dx + dy;
    }


    return dx + dy;
}

/// select word
void ldomWordExList::selectWord( ldomWordEx * word, MoveDirection dir )
{
    selWord = word;
    if ( selWord ) {
        lvPoint middle = word->getMark().getMiddlePoint();
        if ( x==-1 || (dir!=DIR_UP && dir!=DIR_DOWN) )
            x = middle.x;
        y = middle.y;
    } else {
        x = y = -1;
    }
}

/// select next word in specified direction
ldomWordEx * ldomWordExList::selectNextWord( MoveDirection dir, int moveBy )
{
    if ( !selWord )
        return selectMiddleWord();
    pattern.clear();
    for ( int i=0; i<moveBy; i++ ) {
        ldomWordEx * word = findNearestWord( x, y, dir );
        if ( word )
            selectWord( word, dir );
    }
    return selWord;
}

/// select middle word in range
ldomWordEx * ldomWordExList::selectMiddleWord() {
    if ( minx==-1 )
        init();
    ldomWordEx * word = findNearestWord( (maxx+minx)/2, (miny+maxy)/2, DIR_ANY );
    selectWord(word, DIR_ANY);
    return word;
}

ldomWordEx * ldomWordExList::findWordByPattern()
{
    ldomWordEx * lastBefore = NULL;
    ldomWordEx * firstAfter = NULL;
    bool selReached = false;
    for ( int i=0; i<length(); i++ ) {
        ldomWordEx * item = get(i);
        if ( item==selWord )
            selReached = true;
        lString32 text = item->getText();
        text.lowercase();
        bool flg = true;
        for ( int j=0; j<pattern.length(); j++ ) {
            if ( j>=text.length() ) {
                flg = false;
                break;
            }
            lString32 chars = pattern[j];
            chars.lowercase();
            bool charFound = false;
            for ( int k=0; k<chars.length(); k++ ) {
                if ( chars[k]==text[j] ) {
                    charFound = true;
                    break;
                }
            }
            if ( !charFound ) {
                flg = false;
                break;
            }
        }
        if ( !flg )
            continue;
        if ( selReached ) {
            if ( firstAfter==NULL )
                firstAfter = item;
        } else {
            lastBefore = item;
        }
    }

    if ( firstAfter )
        return firstAfter;
    else
        return lastBefore;
}

/// try append search pattern and find word
ldomWordEx * ldomWordExList::appendPattern(lString32 chars)
{
    pattern.add(chars);
    ldomWordEx * foundWord = findWordByPattern();

    if ( foundWord ) {
        selectWord(foundWord, DIR_ANY);
    } else {
        pattern.erase(pattern.length()-1, 1);
    }
    return foundWord;
}

/// remove last character from pattern and try to search
ldomWordEx * ldomWordExList::reducePattern()
{
    if ( pattern.length()==0 )
        return NULL;
    pattern.erase(pattern.length()-1, 1);
    ldomWordEx * foundWord = findWordByPattern();

    if ( foundWord )
        selectWord(foundWord, DIR_ANY);
    return foundWord;
}

/// find word nearest to specified point
ldomWordEx * ldomWordExList::findNearestWord( int x, int y, MoveDirection dir ) {
    if ( !length() )
        return NULL;
    int bestDistance = -1;
    ldomWordEx * bestWord = NULL;
    ldomWordEx * defWord = (dir==DIR_LEFT || dir==DIR_UP) ? get(length()-1) : get(0);
    int i;
    if ( dir==DIR_LEFT || dir==DIR_RIGHT ) {
        int thisLineY = -1;
        int thisLineDy = -1;
        for ( i=0; i<length(); i++ ) {
            ldomWordEx * item = get(i);
            lvPoint middle = item->getMark().getMiddlePoint();
            int dy = middle.y - y;
            if ( dy<0 ) dy = -dy;
            if ( thisLineY==-1 || thisLineDy>dy ) {
                thisLineY = middle.y;
                thisLineDy = dy;
            }
        }
        ldomWordEx * nextLineWord = NULL;
        for ( i=0; i<length(); i++ ) {
            ldomWordEx * item = get(i);
            if ( dir!=DIR_ANY && item==selWord )
                continue;
            ldomMarkedRange * mark = &item->getMark();
            lvPoint middle = mark->getMiddlePoint();
            switch ( dir ) {
            case DIR_LEFT:
                if ( middle.y<thisLineY )
                    nextLineWord = item; // last word of prev line
                if ( middle.x>=x )
                    continue;
                break;
            case DIR_RIGHT:
                if ( nextLineWord==NULL && middle.y>thisLineY )
                    nextLineWord = item; // first word of next line
                if ( middle.x<=x )
                    continue;
                break;
            case DIR_UP:
            case DIR_DOWN:
            case DIR_ANY:
                // none
                break;
            }
            if ( middle.y!=thisLineY )
                continue;
            int dist = mark->calcDistance(x, y, dir);
            if ( bestDistance==-1 || dist<bestDistance ) {
                bestWord = item;
                bestDistance = dist;
            }
        }
        if ( bestWord!=NULL )
            return bestWord; // found in the same line
        if ( nextLineWord!=NULL  )
            return nextLineWord;
        return defWord;
    }
    for ( i=0; i<length(); i++ ) {
        ldomWordEx * item = get(i);
        if ( dir!=DIR_ANY && item==selWord )
            continue;
        ldomMarkedRange * mark = &item->getMark();
        lvPoint middle = mark->getMiddlePoint();
        if ( dir==DIR_UP && middle.y >= y )
            continue;
        if ( dir==DIR_DOWN && middle.y <= y )
            continue;

        int dist = mark->calcDistance(x, y, dir);
        if ( bestDistance==-1 || dist<bestDistance ) {
            bestWord = item;
            bestDistance = dist;
        }
    }
    if ( bestWord!=NULL )
        return bestWord;
    return defWord;
}

void ldomWordExList::init()
{
    if ( !length() )
        return;
    for ( int i=0; i<length(); i++ ) {
        ldomWordEx * item = get(i);
        lvPoint middle = item->getMark().getMiddlePoint();
        if ( i==0 || minx > middle.x )
            minx = middle.x;
        if ( i==0 || maxx < middle.x )
            maxx = middle.x;
        if ( i==0 || miny > middle.y )
            miny = middle.y;
        if ( i==0 || maxy < middle.y )
            maxy = middle.y;
    }
}


class ldomTextCollector : public ldomNodeCallback
{
private:
    bool newBlock;
    lChar32  delimiter;
    lChar32 imageReplacement;
    LVArray<ldomNode*> * imageNodes;
    lString32 text;
public:
    ldomTextCollector( lChar32 blockDelimiter, lChar32 imageReplacementChar, LVArray<ldomNode*> * imageNodesArray )
        : newBlock(true), delimiter( blockDelimiter)
        , imageReplacement(imageReplacementChar), imageNodes(imageNodesArray)
    {
    }
    /// destructor
    virtual ~ldomTextCollector() { }
    /// called for each found text fragment in range
    virtual void onText( ldomXRange * nodeRange )
    {
        if ( newBlock && !text.empty()) {
            text << delimiter;
        }
        lString32 txt = nodeRange->getStart().getNode()->getText();
        int start = nodeRange->getStart().getOffset();
        int end = nodeRange->getEnd().getOffset();
        if ( start < end ) {
            text << txt.substr( start, end-start );
        }
        newBlock = false;
    }
    /// called for each found node in range
    virtual bool onElement( ldomXPointerEx * ptr )
    {
#if BUILD_LITE!=1
        ldomNode * elem = (ldomNode *)ptr->getNode();
        // Allow tweaking that with hints
        css_style_ref_t style = elem->getStyle();
        lvdom_element_render_method rm = elem->getRendMethod();
        if ( rm == erm_invisible ) {
            return false;
        }
        if ( STYLE_HAS_CR_HINT(style, TEXT_SELECTION_SKIP) ) {
            return false;
        }
        if ( STYLE_HAS_CR_HINT(style, TEXT_SELECTION_INLINE) ) {
            newBlock = false;
        }
        else if ( STYLE_HAS_CR_HINT(style, TEXT_SELECTION_BLOCK) ) {
            newBlock = true;
        }
        else if ( elem->getNodeId() == el_br ) {
            newBlock = true;
        }
        else if ( rm == erm_inline ) {
            // Don't set newBlock if rendering method is erm_inline,
            // no matter the original CSS display.
            // (Don't reset any previously set and not consumed newBlock)
        }
        else {
            // For other rendering methods (that would bring newBlock=true),
            // look at the initial CSS display, as we might have boxed some
            // inline-like elements for rendering purpose.
            css_display_t d = style->display;
            if ( d <= css_d_inline || d == css_d_inline_block || d == css_d_inline_table ) {
                // inline, ruby; consider inline-block/-table as inline, in case
                // they don't contain much (if they do, some inner block element
                // will set newBlock=true).
            }
            else {
                // Otherwise, it's a block like node, and we want a \n before the next text
                newBlock = true;
            }
        }
        if ( imageReplacement && elem->isImage() ) {
            if ( newBlock ) {
                if ( !text.empty() ) {
                    text << delimiter;
                }
                newBlock = false;
            }
            text << imageReplacement;
            if ( imageNodes )
                imageNodes->add(elem);
            return false; // don't walk into SVG tags
        }
        return true;
#else
        newBlock = true;
        return true;
#endif
    }
    /// get collected text
    lString32 getText() { return text; }
};

/// returns text between two XPointer positions
lString32 ldomXRange::getRangeText( lChar32 blockDelimiter, lChar32 imageReplacement, LVArray<ldomNode*> * imageNodes )
{
    ldomTextCollector callback( blockDelimiter, imageReplacement, imageNodes );
    forEach( &callback );
    if ( imageReplacement && _end.isImage() ) {
        // ldomXRange::forEach will consider _end as excluded. If _end is an image,
        // it is part of the selection, so add it.
        callback.onElement( &_end );
    }
    return removeSoftHyphens( callback.getText() );
}

lChar32 ldomXPointer::getChar()
{
    ldomNode * node = getNode();
    if ( !node || !node->isText() )
        return 0;
    lString32 text = node->getText();
    int textLen = text.length();
    int offset = _data->getOffset();
    if ( offset >= textLen || offset < 0 )
        return 0;
    return text[offset];
}

/// returns href attribute of <A> element, plus xpointer of <A> element itself
lString32 ldomXPointer::getHRef(ldomXPointer & a_xpointer)
{
    if ( isNull() )
        return lString32::empty_str;
    ldomNode * node = getNode();
    while ( node && !node->isElement() )
        node = node->getParentNode();
    while ( node && node->getNodeId()!=el_a )
        node = node->getParentNode();
    if ( !node )
        return lString32::empty_str;
    a_xpointer.setNode(node);
    a_xpointer.setOffset(0);
    lString32 ref = node->getAttributeValue( LXML_NS_ANY, attr_href );
    if (!ref.empty() && ref[0] != '#')
        ref = DecodeHTMLUrlString(ref);
    return ref;
}

/// returns href attribute of <A> element, null string if not found
lString32 ldomXPointer::getHRef()
{
    ldomXPointer unused_a_xpointer;
    return getHRef(unused_a_xpointer);
}

/// returns href attribute of <A> element, plus xpointer of <A> element itself
lString32 ldomXRange::getHRef(ldomXPointer & a_xpointer)
{
    if ( isNull() )
        return lString32::empty_str;
    return _start.getHRef(a_xpointer);
}

/// returns href attribute of <A> element, null string if not found
lString32 ldomXRange::getHRef()
{
    if ( isNull() )
        return lString32::empty_str;
    return _start.getHRef();
}


ldomDocument * LVParseXMLStream( LVStreamRef stream,
                              const elem_def_t * elem_table,
                              const attr_def_t * attr_table,
                              const ns_def_t * ns_table )
{
    if ( stream.isNull() )
        return NULL;
    bool error = true;
    ldomDocument * doc;
    doc = new ldomDocument();
    doc->setDocFlags( 0 );

    // The writer uses doc when destroyed: scope it so this happens before any delete
    {
    ldomDocumentWriter writer(doc);
    doc->setNodeTypes( elem_table );
    doc->setAttributeTypes( attr_table );
    doc->setNameSpaceTypes( ns_table );

    /// FB2 format
    LVFileFormatParser * parser = new LVXMLParser(stream, &writer);
    if ( parser->CheckFormat() ) {
        if ( parser->Parse() ) {
            error = false;
        }
    }
    delete parser;
    }
    if ( error ) {
        delete doc;
        doc = NULL;
    }
    return doc;
}

ldomDocument * LVParseHTMLStream( LVStreamRef stream,
                              const elem_def_t * elem_table,
                              const attr_def_t * attr_table,
                              const ns_def_t * ns_table )
{
    if ( stream.isNull() )
        return NULL;
    bool error = true;
    ldomDocument * doc;
    doc = new ldomDocument();
    doc->setDocFlags( 0 );

    // The writer uses doc when destroyed: scope it so this happens before any delete
    {
    ldomDocumentWriterFilter writerFilter(doc, false, HTML_AUTOCLOSE_TABLE);
    doc->setNodeTypes( elem_table );
    doc->setAttributeTypes( attr_table );
    doc->setNameSpaceTypes( ns_table );

    /// FB2 format
    LVFileFormatParser * parser = new LVHTMLParser(stream, &writerFilter);
    if ( parser->CheckFormat() ) {
        if ( parser->Parse() ) {
            error = false;
        }
    }
    delete parser;
    }
    if ( error ) {
        delete doc;
        doc = NULL;
    }
    return doc;
}

#if 0
static lString32 escapeDocPath( lString32 path )
{
    for ( int i=0; i<path.length(); i++ ) {
        lChar32 ch = path[i];
        if ( ch=='/' || ch=='\\')
            path[i] = '_';
    }
    return path;
}
#endif

/////////////////////////////////////////////////////////////////
/// ldomDocumentFragmentWriter
// Used for EPUB with each individual HTML files in the EPUB,
// drives ldomDocumentWriter to build one single document from them.

lString32 ldomDocumentFragmentWriter::convertId( lString32 id )
{
    if ( !codeBasePrefix.empty() ) {
        return codeBasePrefix + "_" + " " + id;//add a space for later
    }
    return id;
}

lString32 ldomDocumentFragmentWriter::convertHref( lString32 href )
{
    if ( href.pos("://")>=0 )
        return href; // fully qualified href: no conversion
    // (URI schemes are case insensitive; substr() to not uppercase a huge base64 string)
    if ( href.length() > 10 && href[4] == ':' && href.substr(0, 11).startsWithNoCase(lString32("data:image/")) )
        return href; // base64 encoded image (<img src="data:image/png;base64,iVBORw0KG...>): no conversion

    //CRLog::trace("convertHref(%s, codeBase=%s, filePathName=%s)", LCSTR(href), LCSTR(codeBase), LCSTR(filePathName));

    if (href[0] == '#') {
        // Link to anchor in the same docFragment
        lString32 replacement = pathSubstitutions.get(filePathName);
        if (replacement.empty())
            return href;
        lString32 p = cs32("#") + replacement + "_" + " " + href.substr(1);
        //CRLog::trace("href %s -> %s", LCSTR(href), LCSTR(p));
        return p;
    }

    // href = LVCombinePaths(codeBase, href);

    // Depending on what's calling us, href may or may not have
    // gone thru DecodeHTMLUrlString() to decode %-encoded bits.
    // We'll need to try again with DecodeHTMLUrlString() if not
    // initially found in "pathSubstitutions" (whose filenames went
    // thru DecodeHTMLUrlString(), and so did 'codeBase').

    // resolve relative links
    lString32 p, id; // path, id
    if ( !href.split2("#", p, id) )
        p = href;
    if ( p.empty() ) {
        //CRLog::trace("codebase = %s -> href = %s", LCSTR(codeBase), LCSTR(href));
        if ( codeBasePrefix.empty() )
            return LVCombinePaths(codeBase, href);
        p = codeBasePrefix;
    }
    else {
        lString32 replacement = pathSubstitutions.get(LVCombinePaths(codeBase, p));
        //CRLog::trace("href %s -> %s", LCSTR(p), LCSTR(replacement));
        if ( !replacement.empty() )
            p = replacement;
        else {
            // Try again after DecodeHTMLUrlString()
            p = DecodeHTMLUrlString(p);
            replacement = pathSubstitutions.get(LVCombinePaths(codeBase, p));
            if ( !replacement.empty() )
                p = replacement;
            else
                return LVCombinePaths(codeBase, href);
        }
        //else
        //    p = codeBasePrefix;
        //p = LVCombinePaths( codeBase, p ); // relative to absolute path
    }
    if ( !id.empty() )
        p << '_' << ' ' << id;

    p = cs32("#") + p;

    //CRLog::debug("converted href=%s to %s", LCSTR(href), LCSTR(p) );

    return p;
}

void ldomDocumentFragmentWriter::setCodeBase( lString32 fileName )
{
    filePathName = fileName;
    codeBasePrefix = pathSubstitutions.get(fileName);
    codeBase = LVExtractPath(filePathName);
    if ( codeBasePrefix.empty() ) {
        CRLog::trace("codeBasePrefix is empty for path %s", LCSTR(fileName));
        codeBasePrefix = pathSubstitutions.get(fileName);
    }
}

/// called on attribute
void ldomDocumentFragmentWriter::OnAttribute( const lChar32 * nsname, const lChar32 * attrname, const lChar32 * attrvalue )
{
    if ( insideTag ) {
        // If inside <svg>, don't convert id="foo" (and so, neither href="#foo"): they
        // refer to elements inside the currently parsed <svg>, and the id= may be
        // referenced by some other SVG constructs like clip-path="url(#foo)".
        if ( !lStr_cmp(attrname, "href") ) {
            if ( ((ldomDocumentWriter*)parent)->isInsideSVG() && attrvalue[0] == U'#' )
                parent->OnAttribute(nsname, attrname, attrvalue);
            else
                parent->OnAttribute(nsname, attrname, convertHref(lString32(attrvalue)).c_str() );
        } else if ( !lStr_cmp(attrname, "id") ) {
            if ( ((ldomDocumentWriter*)parent)->isInsideSVG() )
                parent->OnAttribute(nsname, attrname, attrvalue);
            else
                parent->OnAttribute(nsname, attrname, convertId(lString32(attrvalue)).c_str() );
        } else if ( !lStr_cmp(attrname, "src") ) {
            parent->OnAttribute(nsname, attrname, convertHref(lString32(attrvalue)).c_str() );
            // We should probably handle 'background' the same way, but it is rare, let's not bother.
        } else if ( !lStr_cmp(attrname, "name") ) {
            //CRLog::trace("name attribute = %s", LCSTR(lString32(attrvalue)));
            parent->OnAttribute(nsname, attrname, convertId(lString32(attrvalue)).c_str() );
        } else if ( !lStr_cmp(attrname, "data") && ((ldomDocumentWriter*)parent)->getCurrentNodeId() == el_object ) {
            parent->OnAttribute(nsname, attrname, convertHref(lString32(attrvalue)).c_str() );
        } else {
            parent->OnAttribute(nsname, attrname, attrvalue);
        }
    } else {
        if (insideHtmlTag) {
            // Grab attributes from <html dir="rtl" lang="he"> (not included in the DOM)
            // to reinject them in <DocFragment>
            if ( !lStr_cmp(attrname, "dir") )
                htmlDir = attrvalue;
            else if ( !lStr_cmp(attrname, "lang") )
                htmlLang = attrvalue;
            else if ( !lStr_cmp(attrname, "style") )
                htmlStyle = attrvalue;
            else if ( !lStr_cmp(attrname, "class") )
                htmlClass = attrvalue;
        }
        else if ( styleDetectionState ) {
            // We won't include this <link/> element in the DOM, but we'll include the
            // stylesheet href in an inner element. We need to analyze and remember some
            // attributes as we meet them here to decide if it is a valid stylesheet link
            // when done with it in OnTagBody().
            if ( !lStr_cmp(attrname, "rel") ) { // rel="stylesheet" required
                if ( lString32(attrvalue).lowercase() == U"stylesheet" )
                    styleDetectionState |= 0x02; // bit 2 required
                else
                    styleDetectionState |= 0x80; // not a stylesheet (bit 8 set)
            }
            else if ( !lStr_cmp(attrname, "type") ) { // type="text/css" optional, but any other value is invalid
                if ( lString32(attrvalue).lowercase() != U"text/css")
                    styleDetectionState |= 0x80; // not a stylesheet (bit 8 set)
            }
            else if ( !lStr_cmp(attrname, "href") ) { // href= required
                styleDetectionState |= 0x04; // bit 4 required
                lString32 href = attrvalue;
                tmpStylesheetLink = href;
            }
            else if ( !lStr_cmp(attrname, "media") ) { // media= optional
                lString32 media = attrvalue;
                tmpStylesheetMediaCondition = media;
            }
        }
    }
}

/// called on opening tag
ldomNode * ldomDocumentFragmentWriter::OnTagOpen( const lChar32 * nsname, const lChar32 * tagname )
{
    if ( insideTag ) {
        return parent->OnTagOpen(nsname, tagname);
    } else {
        if ( !lStr_cmp(tagname, "link") ) {
            styleDetectionState = 1; // See OnAttribute() above: bit 1 required
            tmpStylesheetLink.clear();
            tmpStylesheetMediaCondition.clear();
        }
        else if ( !lStr_cmp(tagname, "style") )
            headStyleState = 1;
        else if ( !lStr_cmp(tagname, "html") ) {
            insideHtmlTag = true;
            htmlDir.clear();
            htmlLang.clear();
            htmlStyle.clear();
            htmlClass.clear();
        }
    }

    // When meeting the <body> of each of an EPUB's embedded HTML files,
    // we will insert into parent (the ldomDocumentWriter that makes out a single
    // document) a <DocFragment> wrapping that <body>. It may end up as:
    //
    //   <DocFragment StyleSheet="OEBPS/Styles/main.css" id="_doc_fragment_2">
    //     <stylesheet href="OEBPS/Text/">
    //       @import url("../Styles/other.css");
    //       @import url(path_to_3rd_css_file) screen and (color);
    //       here is <HEAD><STYLE> content
    //     </stylesheet>
    //     <body>
    //       here is original <BODY> content
    //     </body>
    //   </DocFragment>
    //
    // (Why one css file link in an attribute and others in the tag?
    // I suppose it's because attribute values are hashed and stored only
    // once, so it saves space in the DOM/cache for documents with many
    // fragments and a single CSS link, which is the most usual case.)

    if ( !insideTag && baseTag==tagname ) { // with EPUBs: baseTag="body"
        insideTag = true;
        baseTagMet = true;
        if ( !baseTagReplacement.empty() ) { // with EPUBs: baseTagReplacement="DocFragment"
            baseElement = parent->OnTagOpen(U"", baseTagReplacement.c_str()); // start <DocFragment
            lastBaseElement = baseElement;
            if ( stylesheetLinks.length() > 0 && stylesheetLinksMediaConditions[0].empty() ) {
                // First <link rel="stylesheet"> has no media= condition: we can add it as an
                // attribute to our DocFragment, so we may avoid creating a child element
                // for 2nd++ stylesheets if there aren't any, to save creating a text node
                // and just use an attribute (but if it has a media=, we'll need to put it
                // inside the child <stylesheet> element).
                // Add attribute <DocFragment StyleSheet="path_to_css_1st_file"
                lString32 stylesheetFile = LVCombinePaths( codeBase, stylesheetLinks[0] );
                parent->OnAttribute(U"", U"StyleSheet", stylesheetFile.c_str() );
                CRLog::debug("Setting StyleSheet attribute to %s for document fragment", LCSTR(stylesheetFile) );
                stylesheetLinks.erase(0, 1);
                stylesheetLinksMediaConditions.erase(0, 1);
            }
            if ( !codeBasePrefix.empty() ) // add attribute <DocFragment id="..html_file_name"
                parent->OnAttribute(U"", U"id", codeBasePrefix.c_str() );
            if ( !htmlDir.empty() ) // add attribute <DocFragment dir="rtl" from <html dir="rtl"> tag
                parent->OnAttribute(U"", U"dir", htmlDir.c_str() );
            if ( !htmlLang.empty() ) // add attribute <DocFragment lang="ar" from <html lang="ar"> tag
                parent->OnAttribute(U"", U"lang", htmlLang.c_str() );
            if ( !htmlStyle.empty() ) // add attribute <DocFragment style="..." from <html style="..."> tag
                parent->OnAttribute(U"", U"style", htmlStyle.c_str() );
            if ( !htmlClass.empty() ) // add attribute <DocFragment class="..." from <html class="..."> tag
                parent->OnAttribute(U"", U"class", htmlClass.c_str() );
            if (this->m_nonlinear)
                parent->OnAttribute(U"", U"NonLinear", U"" );
            if ( !fragmentType.empty() ) // let it known if any
                parent->OnAttribute(U"", U"T", fragmentType.c_str() );
            if ( !filePathName.empty() ) // may help users find the file to investigate in the EPUB
                parent->OnAttribute(U"", U"Source", filePathName.c_str() );

            parent->OnTagBody(); // inside <DocFragment>
            if ( !headStyleText.empty() || stylesheetLinks.length() > 0 ) {
                // add stylesheet element as child of <DocFragment>: <stylesheet href="...">
                parent->OnTagOpen(U"", U"stylesheet");
                parent->OnAttribute(U"", U"href", codeBase.c_str() );
                // Add all other <link> stylesheets as @import url() in this element,
                // before the original <head><style> content.
                lString32 imports;
                for (int i = 0; i < stylesheetLinks.length(); i++) {
                    lString32 import("@import url(\"");
                    import << stylesheetLinks.at(i);
                    import << "\")";
                    if ( !stylesheetLinksMediaConditions.at(i).empty() ) {
                        import << " ";
                        import << stylesheetLinksMediaConditions.at(i);
                    }
                    import << ";\n";
                    imports << import;
                }
                stylesheetLinks.clear();
                stylesheetLinksMediaConditions.clear();
                lString32 styleText = imports + headStyleText;
                // Add it to <DocFragment><stylesheet>, so it becomes:
                //   <stylesheet href="...">
                //     @import url(path_to_css_2nd_file);
                //     @import url(path_to_css_3rd_file) screen and (color);
                //     here is <HEAD><STYLE> content
                //   </stylesheet>
                parent->OnTagBody();
                parent->OnText(styleText.c_str(), styleText.length(), 0);
                parent->OnTagClose(U"", U"stylesheet");
                // done with <DocFragment><stylesheet>...</stylesheet>
            }
            // Finally, create <body> and go on.
            // The styles we have just set via <stylesheet> element and
            // StyleSheet= attribute will be applied by this OnTagOpen("body")
            // (including those that may apply to body itself), push()'ing
            // the previous stylesheet state, that will be pop()'ed when the
            // ldomElementWriter for DocFragment is left/destroyed (by onBodyExit(),
            // because this OnTagOpen has set to it _stylesheetIsSet).
            parent->OnTagOpen(U"", baseTag.c_str());
            // Calling parent->OnTagBody() here shouldn't be needed, as
            // it will be done when the parser that called us will call
            // ldomDocumentFragmentWriter::OnTagBody() below. Doing it
            // here would have it done twice, and can cause issues with
            // styles and font set on this BODY element. So don't do it.
            // parent->OnTagBody();
            return baseElement;
        }
    }
    return NULL;
}

/// called on closing tag
void ldomDocumentFragmentWriter::OnTagClose( const lChar32 * nsname, const lChar32 * tagname, bool self_closing_tag )
{
    styleDetectionState = headStyleState = 0;
    if ( insideTag && baseTag==tagname ) {
        insideTag = false;
        if ( !baseTagReplacement.empty() ) {
            parent->OnTagClose(U"", baseTag.c_str());
            parent->OnTagClose(U"", baseTagReplacement.c_str());
        }
        baseElement = NULL;
        return;
    }
    if ( insideTag )
        parent->OnTagClose(nsname, tagname, self_closing_tag);
}

/// called after > of opening tag (when entering tag body) or just before /> closing tag for empty tags
void ldomDocumentFragmentWriter::OnTagBody()
{
    if ( insideTag ) {
        parent->OnTagBody();
    }
    else if ( insideHtmlTag ) {
        insideHtmlTag = false;
    }
    if ( styleDetectionState ) { // <link.../> closing
        // Check we have meet all required attributes, and that nothing made it invalid
        if ( (styleDetectionState & 0x07) && !(styleDetectionState & 0x80) ) {
            stylesheetLinks.add(tmpStylesheetLink);
            stylesheetLinksMediaConditions.add(tmpStylesheetMediaCondition);
        }
        styleDetectionState = 0;
    }
}



/////////////////////////////////////////////////////////////////
/// ldomDocumentWriterFilter
// Used to parse lousy HTML in formats: HTML, CHM, PDB(html)
// For all these document formats, it is fed by HTMLParser that does
// convert to lowercase the tag names and attributes.
// ldomDocumentWriterFilter does then deal with auto-closing unbalanced
// HTML tags according to the rules set in crengine/src/lvxml.cpp HTML_AUTOCLOSE_TABLE[]

/** \brief callback object to fill DOM tree

    To be used with XML parser as callback object.

    Creates document according to incoming events.

    Autoclose HTML tags.
*/

void ldomDocumentWriterFilter::setClass( const lChar32 * className, bool overrideExisting )
{
    ldomNode * node = _currNode->_element;
    if ( overrideExisting || !node->hasAttribute(attr_class) ) {
        node->setAttributeValue(LXML_NS_NONE, attr_class, className);
    }
}

void ldomDocumentWriterFilter::appendStyle( const lChar32 * style )
{
    ldomNode * node = _currNode->_element;

    // Append to the style attribute even if embedded styles are disabled
    // at loading time, otherwise it won't be there if we enable them later
    // if (!_document->getDocFlag(DOC_FLAG_ENABLE_INTERNAL_STYLES))
    //     return; // disabled

    lString32 oldStyle = node->getAttributeValue(attr_style);
    if ( !oldStyle.empty() && oldStyle.lastChar()!=';' )
        oldStyle << "; ";
    oldStyle << style;
    node->setAttributeValue(LXML_NS_NONE, attr_style, oldStyle.c_str());
}

// Legacy auto close handler (gDOMVersionRequested < 20200824)
void ldomDocumentWriterFilter::AutoClose( lUInt16 tag_id, bool open )
{
    lUInt16 * rule = _rules[tag_id];
    if ( !rule )
        return;
    if ( open ) {
        ldomElementWriter * found = NULL;
        ldomElementWriter * p = _currNode;
        while ( p && !found ) {
            lUInt16 id = p->_element->getNodeId();
            for ( int i=0; rule[i]; i++ ) {
                if ( rule[i]==id ) {
                    found = p;
                    break;
                }
            }
            p = p->_parent;
        }
        // found auto-close target
        if ( found != NULL ) {
            bool done = false;
            while ( !done && _currNode ) {
                if ( _currNode == found )
                    done = true;
                ldomNode * closedElement = _currNode->getElement();
                _currNode = pop( _currNode, closedElement->getNodeId() );
                //ElementCloseHandler( closedElement );
            }
        }
    } else {
        if ( !rule[0] )
            _currNode = pop( _currNode, _currNode->getElement()->getNodeId() );
    }
}

// With gDOMVersionRequested >= 20200824, we use hardcoded rules
// for opening and closing tags, trying to follow what's relevant
// in the HTML Living Standard (=HTML5):
//   https://html.spec.whatwg.org/multipage/parsing.html
// A less frightening introduction is available at:
//   https://htmlparser.info/parser/
//
// Note that a lot of rules and checks in the algorithm are for
// noticing "parser errors", with usually a fallback of ignoring
// it and going on.
// We ensure one tedious requirement: foster parenting of non-table
// elements met while building a table, mostly to not have mis-nested
// content simply ignored and not shown to the user.
// Other tedious requirements not ensured might just have some impact
// on the styling of the content, which should be a minor issue.
//
// It feels that we can simplify it to the following implementation,
// with possibly some cases not handled related to:
// - FORM and form elements (SELECT, INPUT, OPTION...)
// - TEMPLATE, APPLET, OBJECT, MARQUEE
// - Mis-nested HTML/BODY/HEAD
// - Reconstructing the active formatting elements (B, I...) when
//   mis-nested or "on hold" when entering block or table elements.
// - The "adoption agency algorithm" for mis-nested formatting
//   elements (and nested <A>)
// - We may not ignore some opening tag that we normally should
//   (like HEAD or FRAME when in BODY) (but we ignore a standalone
//   sub-table element when not inside a TABLE) as this would
//   complicate the internal parser state.
//
// Of interest:
// https://html.spec.whatwg.org/multipage/parsing.html#parse-state
//   List of "special" elements
//   List of elements for rules "have a particular element in X scope"
// https://html.spec.whatwg.org/multipage/parsing.html#tree-construction
//   Specific rules when start or end tag of specific elements is met

// Scope are for limiting ancestor search when looking for a previous
// element to close (a closing tag may be ignored if no opening tag is
// found in the specified scope)
enum ScopeType {
HTML_SCOPE_NONE = 0,       // no stop tag
HTML_SCOPE_MAIN,           // HTML, TABLE, TD, TH, CAPTION, APPLET, MARQUEE, OBJECT, TEMPLATE
HTML_SCOPE_LIST_ITEM,      // = SCOPE_MAIN + OL, UL
HTML_SCOPE_BUTTON,         // = SCOPE_MAIN + BUTTON (not used, only used with P that we handle specifically)
HTML_SCOPE_TABLE,          // HTML, TABLE, TEMPLATE
HTML_SCOPE_SELECT,         // All elements stop, except OPTGROUP, OPTION
HTML_SCOPE_SPECIALS,       // All specials elements (inline don't close across block/specials elements)
// Next ones are scopes with specific behaviours that may ignore target_id
HTML_SCOPE_OPENING_LI,     // = SCOPE_SPECIALS, minus ADDRESS, DIV, P: close any LI
HTML_SCOPE_OPENING_DT_DD,  // = SCOPE_SPECIALS, minus ADDRESS, DIV, P: close any DT/DD
HTML_SCOPE_OPENING_H1_H6,  // = close current node if H1, H2, H3, H4, H5, H6
HTML_SCOPE_CLOSING_H1_H6,  // = SCOPE_MAIN: close any of H1..H6
HTML_SCOPE_TABLE_TO_TOP,   // = SCOPE_TABLE: close all table sub-elements to end up being TABLE
HTML_SCOPE_TABLE_OPENING_TD_TH, // = SCOPE_TABLE: close any TD/TH
};
// Note: as many elements close a P, we don't handle checking and closing them
// via popUpTo(NULL, el_p, HTML_SCOPE_BUTTON), but we keep the last P as _lastP
// so we can just popUpTo(_lastP) if set when meeting a "close a P" element.

// Boxing elements (id < el_DocFragment) (and DocFragment itself,
// not used with the HTMLParser) are normally added by crengine
// after "delete ldomElementWriter" (which calls onBodyExit()
// which calls initNodeRendMethod()), so after we have closed
// and pass by the element.
// So, we shouldn't meet any in popUpTo() and don't have to wonder
// if we should stop at them, or pass by them.
// Except <mathBox> that might be added when parsing MathML,
// and so can be met when poping up nodes.

lUInt16 ldomDocumentWriterFilter::popUpTo( ldomElementWriter * target, lUInt16 target_id, int scope )
{
    if ( !target ) {
        // Check if there's an element with provided target_id in the stack inside this scope
        ldomElementWriter * tmp = _currNode;
        while ( tmp ) {
            lUInt16 tmpId = tmp->getElement()->getNodeId();
            if ( tmpId < el_DocFragment && tmpId > el_NULL && tmpId != el_mathBox ) {
                // We shouldn't meet any (see comment above), except mathBox
                // (but we can meet the root node when poping </html>)
                crFatalError( 127, "Unexpected boxing element met in ldomDocumentWriterFilter::popUpTo()" );
            }
            if ( target_id && tmpId == target_id )
                break;
            if ( _curFosteredNode && tmp == _curFosteredNode ) {
                // If fostering and we're not closing the fostered node itself,
                // don't go at closing stuff above the fostered node
                tmp = NULL;
                break;
            }
            // Check scope stop tags
            bool stop = false;
            switch (scope) {
                case HTML_SCOPE_MAIN: // stop at HTML/TABLE/TD...
                    if ( tmpId == el_html || tmpId == el_table || tmpId == el_td || tmpId == el_th || tmpId == el_caption ||
                         tmpId == el_applet || tmpId == el_marquee || tmpId == el_object || tmpId == el_template ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_LIST_ITEM: // stop at SCOPE_MAIN + OL, UL
                    if ( tmpId == el_html || tmpId == el_table || tmpId == el_td || tmpId == el_th || tmpId == el_caption ||
                         tmpId == el_applet || tmpId == el_marquee || tmpId == el_object || tmpId == el_template ||
                         tmpId == el_ol || tmpId == el_ul ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_BUTTON: // stop at SCOPE_MAIN + BUTTON
                    if ( tmpId == el_html || tmpId == el_table || tmpId == el_td || tmpId == el_th || tmpId == el_caption ||
                         tmpId == el_applet || tmpId == el_marquee || tmpId == el_object || tmpId == el_template ||
                         tmpId == el_button ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_TABLE: // stop at HTML and TABLE
                    if ( tmpId == el_html || tmpId == el_table || tmpId == el_template ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_SELECT:
                    // This one is different: all elements stop it, except optgroup and option
                    if ( tmpId != el_optgroup && tmpId != el_option ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_SPECIALS: // stop at any "special" element
                    if ( tmpId >= EL_SPECIAL_START && tmpId <= EL_SPECIAL_END ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_OPENING_LI:
                    if ( tmpId == el_li ) {
                        stop = true;
                    }
                    else if ( tmpId >= EL_SPECIAL_START && tmpId <= EL_SPECIAL_END &&
                         tmpId != el_div && tmpId != el_p && tmpId != el_address ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_OPENING_DT_DD:
                    if ( tmpId == el_dt || tmpId == el_dd ) {
                        stop = true;
                    }
                    else if ( tmpId >= EL_SPECIAL_START && tmpId <= EL_SPECIAL_END &&
                         tmpId != el_div && tmpId != el_p && tmpId != el_address ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_OPENING_H1_H6:
                    // Close immediate parent H1...H6, but don't walk up
                    // <H3> ... <H4> : H4 will close H3
                    // <H3> ... <B> ... <H4> : H4 will not close H3
                    if ( tmpId < el_h1 || tmpId > el_h6 ) {
                        tmp = NULL; // Nothing to close
                    }
                    stop = true; // Don't check upper
                    break;
                case HTML_SCOPE_CLOSING_H1_H6:
                    if ( tmpId >= el_h1 && tmpId <= el_h6 ) {
                        stop = true;
                    }
                    else if ( tmpId == el_html || tmpId == el_table || tmpId == el_td || tmpId == el_th || tmpId == el_caption ||
                         tmpId == el_applet || tmpId == el_marquee || tmpId == el_object || tmpId == el_template ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_TABLE_TO_TOP:
                    if ( tmp->_parent && tmp->_parent->getElement()->getNodeId() == el_table ) {
                        stop = true;
                    }
                    else if ( tmpId == el_html || tmpId == el_table || tmpId == el_template ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_TABLE_OPENING_TD_TH:
                    if ( tmpId == el_td || tmpId == el_th ) {
                        stop = true;
                    }
                    else if ( tmpId == el_html || tmpId == el_table || tmpId == el_template ) {
                        tmp = NULL;
                        stop = true;
                    }
                    break;
                case HTML_SCOPE_NONE:
                default:
                    // Never stop, continue up to root node
                    break;
            }
            if ( stop )
                break;
            tmp = tmp->_parent;
        }
        target = tmp; // (NULL if not found, NULL or not if stopped)
    }
    if ( target ) {
        // Assume target is valid and will be found
        while ( _currNode ) {
            // Update state for after this node is closed
            lUInt16 curNodeId = _currNode->getElement()->getNodeId();
            // Reset these flags if we see again these tags (so to
            // at least reconstruct </html><html><body><hr> when
            // meeting </html><hr> and have el_html as the catch all
            // element in SCOPEs working.
            if ( curNodeId == el_body ) {
                _bodyTagSeen = false;
            }
            else if ( curNodeId == el_html ) {
                _headTagSeen = false;
                _htmlTagSeen = false;
            }
            if ( _lastP && _currNode == _lastP )
                _lastP = NULL;
            ldomElementWriter * tmp = _currNode;
            bool done = _currNode == target;
            if ( _curFosteredNode && _currNode == _curFosteredNode ) {
                // If we meet the fostered node, have it closed but don't
                // go at closing above it
                done = true;
                _currNode = _curNodeBeforeFostering;
                _curNodeBeforeFostering = NULL;
                _curFosteredNode = NULL;
            }
            else {
                _currNode = _currNode->_parent;
            }
            ElementCloseHandler( tmp->getElement() );
            delete tmp;
            if ( done )
                break;
        }
    }
    return _currNode ? _currNode->getElement()->getNodeId() : el_NULL;
}

// To give as first parameter to AutoOpenClosePop()
enum ParserStepType {
    PARSER_STEP_TAG_OPENING = 1,
    PARSER_STEP_TAG_CLOSING,
    PARSER_STEP_TAG_SELF_CLOSING,
    PARSER_STEP_TEXT
};

// More HTML5 conforming auto close handler (gDOMVersionRequested >= 20200824)
bool ldomDocumentWriterFilter::AutoOpenClosePop( int step, lUInt16 tag_id )
{
    lUInt16 curNodeId = _currNode ? _currNode->getElement()->getNodeId() : el_NULL;
    if ( !_bodyTagSeen && ( step == PARSER_STEP_TAG_OPENING || step == PARSER_STEP_TEXT) ) {
        // Create some expected containing elements if not yet seen
        if ( !_headTagSeen ) {
            if ( !_htmlTagSeen ) {
                _htmlTagSeen = true;
                if ( tag_id != el_html ) {
                    OnTagOpen(U"", U"html");
                    OnTagBody();
                }
            }
            if ( (tag_id >= EL_IN_HEAD_START && tag_id <= EL_IN_HEAD_END) || tag_id == el_noscript ) {
                _headTagSeen = true;
                if ( tag_id != el_head ) {
                    OnTagOpen(U"", U"head");
                    OnTagBody();
                }
            }
            curNodeId = _currNode ? _currNode->getElement()->getNodeId() : el_NULL;
        }
        if ( tag_id >= EL_IN_BODY_START || (step == PARSER_STEP_TEXT && (curNodeId == el_html || curNodeId == el_head)) ) {
            // Tag usually found inside <body>, or text while being <HTML> or <HEAD>
            // (text while being in <HTML><HEAD><TITLE> should not trigger this):
            // end of <head> and start of <body>
            if ( _headTagSeen )
                OnTagClose(U"", U"head");
            else
                _headTagSeen = true; // We won't open any <head> anymore
            _bodyTagSeen = true;
            if ( tag_id != el_body ) {
                OnTagOpen(U"", U"body");
                OnTagBody();
            }
            curNodeId = _currNode ? _currNode->getElement()->getNodeId() : el_NULL;
        }
    }
    if ( step == PARSER_STEP_TEXT ) // new text: nothing more to do
        return true;

    bool is_self_closing_tag = false;
    switch (tag_id) {
        // These are scaterred among different ranges, so we sadly
        // can't use any range comparisons
        case el_area:
        case el_base:
        case el_br:
        case el_col:
        case el_embed:
        case el_hr:
        case el_image:
        case el_img:
        case el_input:
        case el_link:
        case el_meta:
        case el_param:
        case el_source:
        case el_track:
        case el_wbr:
            is_self_closing_tag = true;
            break;
        default:
            break;
    }

    if ( step == PARSER_STEP_TAG_OPENING ) {
        // A new element with tag_id will be created after we return
        // We should
        // - create implicit parent elements for tag_id if not present (partially
        //   done for HTML/HEAD/BODY elements above)
        // - close elements that should be closed by this tag_id (some with optional
        //   end tags and others that the spec says so)
        // - keep a note if it's self-closing so we can close it when appropriate
        // - ignore this opening tag in some cases

        // Table elements can be ignored, create missing elements
        // and/or close some others
        if ( tag_id == el_th || tag_id == el_td ) {
            // Close any previous TD/TH in table scope if any
            curNodeId = popUpTo(NULL, 0, HTML_SCOPE_TABLE_OPENING_TD_TH);
            // We should be in a table or sub-table element
            // (a standalone TD is ignored)
            if ( curNodeId < el_table || curNodeId > el_tr )
                return false; // Not in a table context: ignore this TD/TH
            // We must be in a TR. If we're not, have missing elements created
            if ( curNodeId != el_tr ) {
                // This will create all the other missing elements if needed
                OnTagOpen(U"", U"tr");
                OnTagBody();
            }
        }
        else if ( tag_id == el_tr ) {
            // Close any previous TR in table scope if any
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_TABLE);
            // We should be in a table or sub-table element
            // (a standalone TR is ignored)
            if ( curNodeId < el_table || curNodeId > el_tfoot )
                return false; // Not in a table context: ignore this TR
            // We must be in a THEAD/TBODY/TFOOT. If we're not, have missing elements created
            if ( curNodeId < el_thead || curNodeId > el_tfoot ) {
                // This will create all the other missing elements if needed
                OnTagOpen(U"", U"tbody");
                OnTagBody();
            }
        }
        else if ( tag_id == el_col ) {
            // Close any previous COL in table scope if any
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_TABLE);
            // We should be in a table or sub-table element
            if ( curNodeId < el_table || curNodeId > el_td )
                return false; // Not in a table context: ignore this TR
            // We must be in a COLGROUP. If we're not, have missing elements created
            if ( curNodeId != el_colgroup ) {
                // This will create all the other missing elements if needed
                OnTagOpen(U"", U"colgroup");
                OnTagBody();
            }
        }
        else if ( (tag_id >= el_thead && tag_id <= el_tfoot) ||
                   tag_id == el_caption ||
                   tag_id == el_colgroup ) {
            // Close any previous THEAD/TBODY/TFOOT/CAPTION/COLGROUP/COL in table scope if any
            curNodeId = popUpTo(NULL, 0, HTML_SCOPE_TABLE_TO_TOP);
            // We should be in a table element
            if ( curNodeId != el_table )
                return false; // Not in a table context
        }

        if ( tag_id == el_li ) {
            // A LI should close any previous LI, but should stop at specials
            // except ADDRESS, DIV and P (they will so stop at UL/OL and won't
            // close any upper LI that had another level of list opened).
            // Once that LI close, they should also close any P, which will
            // be taken care by followup check.
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_OPENING_LI);
        }
        else if ( tag_id == el_dt || tag_id == el_dd ) {
            curNodeId = popUpTo(NULL, 0, HTML_SCOPE_OPENING_DT_DD);
        }
        else if ( tag_id == el_select ) {
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_SELECT);
        }
        if ( _lastP && tag_id >= EL_SPECIAL_CLOSING_P_START && tag_id <= EL_SPECIAL_CLOSING_P_END ) {
            // All these should close a P "in button scope", meaning until a parent
            // with these tag names is met:
            //   html, table, td, th, caption, applet, marquee, object, template
            // These should all have closed any previous P when opened, except
            // applet, marquee, object, template - but to simplify things, we
            // made them close a P too. So, _lastP is always "in button scope".
            curNodeId = popUpTo(_lastP); // will set _lastP = NULL
            // Note: in "quirks mode", a TABLE should not close a P (should
            // we force this behaviour on old CHM files ? Having the table
            // close a P when it shouldn't will make the following text out
            // of P and possibly not styled as P).
        }
        if ( tag_id >= el_h1 && tag_id <= el_h6 ) {
            // After possibly closing a P, H1...H6 close any H1...H6 direct ancestor
            curNodeId = popUpTo(NULL, 0, HTML_SCOPE_OPENING_H1_H6);
        }
        else if ( curNodeId == el_option && (tag_id == el_optgroup || tag_id == el_option) ) {
            // Close previous option
            curNodeId = popUpTo(_currNode);
        }
        else if ( tag_id >= el_rbc && tag_id <= el_rp ) { // ruby sub-elements
            // The HTML5 specs says that:
            // - we should do that only if there is a RUBY in scope (but we don't check that)
            // - RB and RTC should close implied end tags, meaning: RB RP RT RTC
            // - RP and RT should close implied end tags except RTC, meaning: RB RP RT
            // But they don't mention the old <RBC> that we want to support
            // If we do, we end up with these rules (x for HTML specs, o for our added RBC support)
            //               tags to close
            //     tag_id   RBC RB RTC RT RP
            //     RBC       o  o   o  o  o
            //     RB           x   x  x  x
            //     RTC       o  x   x  x  x
            //     RT        o  x      x  x
            //     RP        o  x      x  x
            if ( tag_id == el_rbc || tag_id == el_rtc ) {
                while ( curNodeId >= el_rbc && curNodeId <= el_rp ) {
                    curNodeId = popUpTo(_currNode);
                }
            }
            else if ( tag_id == el_rb ) {
                while ( curNodeId >= el_rb && curNodeId <= el_rp ) {
                    curNodeId = popUpTo(_currNode);
                }
            }
            else { // el_rt || el_rp
                while ( curNodeId >= el_rbc && curNodeId <= el_rp && curNodeId != el_rtc) {
                    curNodeId = popUpTo(_currNode);
                }
            }
        }

        // Self closing will be handled in OnTagBody
        _curNodeIsSelfClosing = is_self_closing_tag;
    }
    else if ( step == PARSER_STEP_TAG_CLOSING || step == PARSER_STEP_TAG_SELF_CLOSING ) { // Closing, </tag_id> or <tag_id/>
        // We are responsible for poping up to and closing the provided tag_id,
        // or ignoring it if stopped or not found.
        if ( is_self_closing_tag ) {
            // We can ignore this closing tag, except in one case:
            // a standalone closing </BR> (so, not self closing)
            // Specs say we should insert a new/another one
            if ( tag_id == el_br && step == PARSER_STEP_TAG_CLOSING ) {
                OnTagOpen(U"", U"br");
                OnTagBody();
                OnTagClose(U"", U"br", true);
                return true;
            }
            return false; // ignored
        }
        if ( tag_id == curNodeId ) {
            // If closing current node, no need for more checks
            popUpTo(_currNode);
            return true;
        }
        if ( tag_id == el_p && !_lastP ) {
            // </P> without any previous <P> should emit <P></P>
            // Insert new one and pop it
            OnTagOpen(U"", U"p");
            OnTagBody();
            popUpTo(_currNode);
            return true;
        }
        if ( tag_id > EL_SPECIAL_END ) {
            // Inline elements don't close across specials
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_SPECIALS);
        }
        else if ( tag_id >= el_h1 && tag_id <= el_h6 ) {
            // A closing Hn closes any other Hp
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_CLOSING_H1_H6);
        }
        else if ( tag_id == el_li ) {
            // </li> shouldn't close across OL/UL
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_LIST_ITEM);
            // Note: dt/dd (which have the same kind of auto-close previous
            // as LI for the opening tag) do not have any restriction, and
            // will use HTML_SCOPE_MAIN below
        }
        else if ( tag_id >= el_table && tag_id <= el_td ) {
            // Table sub-element: don't cross TABLE
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_TABLE);
        }
        else if ( tag_id >= EL_SPECIAL_START ) {
            // All other "specials" close across nearly everything
            // except TABLE/TH/TD/CAPTION
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_MAIN);
        }
        else {
            // Boxing elements are normally added by crengine after
            // "delete ldomElementWriter" (which calls onBodyExit()
            // which calls initNodeRendMethod()), so after we have
            // closed and pass by the element.
            // So, we shouldn't meet any.
            // But logically, they shouldn't have any limitation
            curNodeId = popUpTo(NULL, tag_id, HTML_SCOPE_NONE);
        }
        // SELECT should close any previous SELECT in HTML_SCOPE_SELECT,
        // which should contain only OPTGROUP and OPTION, but we don't
        // ensure that. So, we don't ensure this closing restriction.
    }

    // (Silences clang warning about 'curNodeId' is never read, if we
    // happen to not had the need to re-check it - but better to keep
    // updating it if we later add stuff that does use it)
    (void)curNodeId;

    return true;
}
bool ldomDocumentWriterFilter::CheckAndEnsureFosterParenting(lUInt16 tag_id)
{
    if ( !_currNode )
        return false;
    lUInt16 curNodeId = _currNode->getElement()->getNodeId();
    if ( curNodeId >= el_table && curNodeId <= el_tr && curNodeId != el_caption ) {
        if ( tag_id < el_table || tag_id > el_td ) {
            // Non table sub-element met as we expect only a table sub-element.
            // Ensure foster parenting: this node (and its content) is to be
            // inserted as a previous sibling of the table element we are in
            _curNodeBeforeFostering = NULL;
            // Look for the containing table element
            ldomElementWriter * elem = _currNode;
            while ( elem ) {
                if ( elem->getElement()->getNodeId() == el_table ) {
                    break;
                }
                elem = elem->_parent;
            }
            if ( elem ) { // found it
                _curNodeBeforeFostering = _currNode;
                _currNode = elem->_parent; // parent of table
                return true; // Insert the new element in _currNode (the parent of this
                             // table), before its last child (which is this table)
            }
        }
        // We're in a table, and we see an expected sub-table element: all is fine
        return false;
    }
    else if ( _curFosteredNode ) {
        // We've been foster parenting: if we see a table sub-element,
        // stop foster parenting and restore the original noce
        if ( tag_id >= el_table && tag_id <= el_td ) {
            popUpTo(_curFosteredNode);
            // popUpTo() has restored _currNode to _curNodeBeforeFostering and
            // reset _curFosteredNode and _curNodeBeforeFostering to NULL
        }
    }
    return false;
}

ldomNode * ldomDocumentWriterFilter::OnTagOpen( const lChar32 * nsname, const lChar32 * tagname )
{
    // We expect from the parser to always have OnTagBody called
    // after OnTagOpen before any other OnTagOpen
    if ( !_tagBodyCalled ) {
        CRLog::error("OnTagOpen w/o parent's OnTagBody : %s", LCSTR(lString32(tagname)));
        crFatalError();
    }
    // _tagBodyCalled = false;
    // We delay setting _tagBodyCalled=false to below as we may create
    // additional wrappers before inserting this new element

    lUInt16 id = _document->getElementNameIndex(tagname);
    lUInt16 nsid = (nsname && nsname[0]) ? _document->getNsNameIndex(nsname) : 0;

    // http://lib.ru/ books detection (a bit ugly to have this hacked
    // into ldomDocumentWriterFilter, but well, it's been there for ages
    // and it seems quite popular and expected to have crengine handle
    // Lib.ru books without any conversion needed).
    // Detection has been reworked to be done here (in OnTagOpen). It
    // was previously done in ElementCloseHandler/OnTagClose when closing
    // the elements, and as it removed the FORM node from the DOM, it
    // caused a display hash mismatch which made the cache invalid.
    // So, do it here and don't remove any node but make then hidden.
    // Lib.ru books (in the 2 formats that are supported, "Lib.ru html"
    // and "Fine HTML"), have this early in the document:
    //   <div align=right><form action=/INPROZ/ASTURIAS/asturias1_1.txt><select name=format><OPTION...>
    // Having a FORM child of a DIV with align=right is assumed to be
    // quite rare, so check for that.
    bool setDisplayNone = false;
    bool setParseAsPre = false;
    if ( _libRuDocumentToDetect && id == el_form ) {
        // At this point _currNode is still the parent of the FORM that is opening
        if ( _currNode && _currNode->_element->getNodeId() == el_div ) {
            ldomNode * node = _currNode->_element;
            lString32 style = node->getAttributeValue(attr_style);
            // align=right would have been translated to style="text-align: right"
            if ( !style.empty() && style.pos("text-align: right", 0) >= 0 ) {
                _libRuDocumentDetected = true;
                // We can't set this DIV to be display:none as the element
                // has already had setNodeStyle() called and applied, so
                // it would take effect only on re-renderings (and would
                // cause a display hash mismatch).
                // So, we'll set it on the FORM just after it's created below
                setDisplayNone = true;
            }
        }
        // If the first FORM met doesn't match, no need keep detecting
        _libRuDocumentToDetect = false;
    }
    // Fixed 20180503: this was done previously in any case, but now only
    // if _libRuDocumentDetected. We still allow the old behaviour if
    // requested to keep previously recorded XPATHs valid.
    if ( _libRuDocumentDetected || _document->getDOMVersionRequested() < 20180503) {
        // Patch for bad LIB.RU books - BR delimited paragraphs
        // in "Fine HTML" format, that appears as:
        //   <br>&nbsp; &nbsp; &nbsp; Viento fuerte, 1950
        //   <br>&nbsp; &nbsp; &nbsp; Spellcheck [..., with \n every 76 chars]
        if ( id == el_br || id == el_dd ) {
            // Replace such BR with P
            id = el_p;
            _libRuParagraphStart = true; // to trim leading &nbsp;
        } else {
            _libRuParagraphStart = false;
        }
        if ( _libRuDocumentDetected && id == el_pre ) {
            // "Lib.ru html" format is actually minimal HTML with
            // the text wrapped in <PRE>. We will parse this text
            // to build proper HTML with each paragraph wrapped
            // in a <P> (this is done by the XMLParser when we give
            // it TXTFLG_PRE_PARA_SPLITTING).
            // Once that is detected, we don't want it to be PRE
            // anymore (so that on re-renderings, it's not handled
            // as white-space: pre), so we're swapping this PRE with
            // a DIV element. But we need to still parse the text
            // when building the DOM as PRE.
            id = el_div;
            ldomNode * n = _currNode ? _currNode->getElement() : NULL;
            if ( n && n->getNodeId() == el_pre ) {
                // Also close any previous PRE that would have been
                // auto-closed if we kept PRE as PRE (from now on,
                // we'll convert PRE to DIV), as this unclosed PRE
                // would apply to all the text.
                _currNode = pop( _currNode, el_pre);
            }
            else if ( n && n->getNodeId() == el_div && n->hasAttribute( attr_ParserHint ) &&
                        n->getAttributeValue( attr_ParserHint ) == U"ParseAsPre" ) {
                // Also close any previous PRE we already masqueraded
                // as <DIV ParserHint="ParseAsPre">
                _currNode = pop( _currNode, el_div);
            }
            // Below, we'll then be inserting a DIV, which won't be TXTFLG_PRE.
            // We'll need to re-set _flags to be TXTFLG_PRE in our OnTagBody(),
            // after it has called the superclass's OnTagBody(),
            // as ldomDocumentWriter::OnTagBody() will call onBodyEnter() which
            // will have set default styles (so, not TXTFLG_PRE for DIV as its
            // normal style is "white-space: normal").
            // We'll add the attribute ParserHint="ParseAsPre" below so
            // we know it was a PRE and do various tweaks.
            setParseAsPre = true;
        }
    }

    #if MATHML_SUPPORT==1
        if ( (_currNode && _currNode->_insideMathML) || (id == el_math && _document->isDefStyleSet()) ) {
            // This may create a wrapping mathBox around this new element
            _mathMLHelper.handleMathMLtag(this, MATHML_STEP_BEFORE_NEW_CHILD, id);
        }
    #endif

    bool tag_accepted = true;
    bool insert_before_last_child = false;
    if (_document->getDOMVersionRequested() >= 20200824) { // A little bit more HTML5 conformance
        if ( tagname && tagname[0] == '?' ) {
            // The XML parser feeds us XML processing instructions like '<?xml ... ?>'
            // Firefox wraps them in a comment <!--?xml ... ?-->.
            // As we ignore comments, ignore them too.
            tag_accepted = false;
        }
        else if ( CheckAndEnsureFosterParenting(id) ) {
            // https://html.spec.whatwg.org/multipage/parsing.html#foster-parent
            // If non-sub-table element opening while we're still
            // inside sub-table non-TD/TH elements, we should
            // do foster parenting: insert the node as the previous
            // sibling of the TABLE element we're dealing with
            insert_before_last_child = true;
            // As we'll be inserting a node before the TABLE, which
            // already had its style applied, some CSS selectors matches
            // might no more be valid (i.e. :first-child, DIV + TABLE),
            // so styles could change on the next re-rendering.
            // We don't check if we actually had such selectors as that
            // is complicated from here: we just set styles to be invalid
            // so they are re-computed once the DOM is fully built.
            _document->setNodeStylesInvalidIfLoading(NODE_STYLES_INVALID_FOSTER_PARENTING_OF_INVALID_TABLE_ELEMENT);
        }
        else {
            tag_accepted = AutoOpenClosePop( PARSER_STEP_TAG_OPENING, id );
        }
    }
    else {
        AutoClose( id, true );
    }

    // From now on, we don't create/close any elements, so expect
    // the next event to be OnTagBody (except OnTagAttribute)
    _tagBodyCalled = false;

    if ( !tag_accepted ) {
        // Don't create the element
        // If not accepted, the HTML parser will still call OnTagBody, and might
        // call OnTagAttribute before that. We should ignore them until OnTagBody.
        // No issue with OnTagClose, that can usually ignore stuff.
        _curTagIsIgnored = true;
        return _currNode ? _currNode->getElement() : NULL;
    }

    // Set a flag for OnText to accumulate the content of any <HEAD><STYLE>
    // (We do that after the autoclose above, so that with <HEAD><META><STYLE>,
    // the META is properly closed and we find HEAD as the current node.)
    if ( id == el_style && _currNode && _currNode->getElement()->getNodeId() == el_head ) {
        _inHeadStyle = true;
    }

    _currNode = new ldomElementWriter( _document, nsid, id, _currNode, insert_before_last_child );
    _flags = _currNode->getFlags();

    if ( insert_before_last_child ) {
        _curFosteredNode = _currNode;
    }

    if (_document->getDOMVersionRequested() >= 20200824 && id == el_p) {
        // To avoid checking DOM ancestors with the numerous tags that close a P
        _lastP = _currNode;
    }

    // Some libRu tweaks:
    if ( setParseAsPre ) {
        // Set an attribute on the DIV we just added
        _currNode->getElement()->setAttributeValue(LXML_NS_NONE, attr_ParserHint, U"ParseAsPre");
        // And set this global flag as we'll need to re-enable PRE (as it
        // will be reset by ldomDocumentWriter::OnTagBody() as we won't have
        // proper CSS white-space:pre inheritance) and XMLParser flags.
        _libRuParseAsPre = true;
    }
    if ( setDisplayNone ) {
        // Hide the FORM that was used to detect libRu,
        // now that currNode is the FORM element
        appendStyle( U"display: none" );
    }

    //logfile << " !o!\n";
    return _currNode->getElement();
}

/// called after > of opening tag (when entering tag body)
// Note to avoid confusion: all tags HAVE a body (their content), so this
// is called on all tags.
void ldomDocumentWriterFilter::OnTagBody()
{
    _tagBodyCalled = true;
    if ( _curTagIsIgnored ) {
        _curTagIsIgnored = false; // Done with this ignored tag
        // We don't want ldomDocumentWriter::OnTagBody() to re-init
        // the current node styles (as we ignored this element,
        // _currNode is the previous node, already initNodeStyle()'d)
        return;
    }

    // This superclass OnTagBody() will initNodeStyle() on this node.
    // Some specific handling for the <BODY> tag to deal with HEAD STYLE
    // and LINK is also done there.
    ldomDocumentWriter::OnTagBody();

    if ( _curNodeIsSelfClosing ) {
        // Now that styles are set, we can close the element
        // Let's have it closed properly with flags correctly re set, and so
        // that specific handling in OnTagClose() is done (ex. for <LINK>)
        OnTagClose(NULL, NULL, true);
        return;
    }

    if ( _libRuDocumentDetected ) {
        if ( _libRuParseAsPre ) {
            // The OnTagBody() above might have cancelled TXTFLG_PRE
            // (that the ldomElementWriter inherited from its parent)
            // when ensuring proper CSS white-space inheritance.
            // Re-enable it
            _currNode->_flags |= TXTFLG_PRE;
            // Also set specific XMLParser flags so it spits out
            // <P>... for each paragraph of plain text, so that
            // we get some nice HTML instead
            _flags = TXTFLG_PRE | TXTFLG_PRE_PARA_SPLITTING | TXTFLG_TRIM;
        }
    }
}

void ldomDocumentWriterFilter::OnAttribute( const lChar32 * nsname, const lChar32 * attrname, const lChar32 * attrvalue )
{
    //logfile << "ldomDocumentWriter::OnAttribute() [" << nsname << ":" << attrname << "]";
    //if ( nsname && nsname[0] )
    //    lStr_lowercase( const_cast<lChar32 *>(nsname), lStr_len(nsname) );
    //lStr_lowercase( const_cast<lChar32 *>(attrname), lStr_len(attrname) );

    //CRLog::trace("OnAttribute(%s, %s)", LCSTR(lString32(attrname)), LCSTR(lString32(attrvalue)));

    if ( _curTagIsIgnored ) { // Ignore attributes if tag was ignored
        return;
    }

    // Add the attribute
    lUInt16 attr_ns = (nsname && nsname[0]) ? _document->getNsNameIndex( nsname ) : 0;
    lUInt16 attr_id = (attrname && attrname[0]) ? _document->getAttrNameIndex( attrname ) : 0;

    if ( attr_id == attr_class ) { // class="something" in an ldomDocument
        // To make it less expensive in LVCssSelectorRule::check() when checking classname
        // selectors for a class attribute with multiple classnames (separated by spaces),
        // we append a space now if there is any inside attrvalue (we are provided with it
        // trimmed, so a trailing space will mean there is an inner space)
        lChar32 * c = (lChar32*)attrvalue;
        for ( ; *c != 0; c++) {
            if ( *c == U' ' ) { // There is at least one space
                lString32 new_value = lString32(attrvalue);
                new_value.append(U" ");
                _currNode->addAttribute( attr_ns, attr_id, new_value.c_str() );
                return;
            }
        }
    }

    _currNode->addAttribute( attr_ns, attr_id, attrvalue );

    //logfile << " !a!\n";
}

/// called on closing tag
void ldomDocumentWriterFilter::OnTagClose( const lChar32 * /*nsname*/, const lChar32 * tagname, bool self_closing_tag )
{
    if ( !_tagBodyCalled ) {
        CRLog::error("OnTagClose w/o parent's OnTagBody : %s", LCSTR(lString32(tagname)));
        crFatalError();
    }
    if ( !_currNode || !_currNode->getElement() ) {
        _errFlag = true;
        return;
    }

    //lUInt16 nsid = (nsname && nsname[0]) ? _document->getNsNameIndex(nsname) : 0;
    lUInt16 curNodeId = _currNode->getElement()->getNodeId();
    lUInt16 id = tagname ? _document->getElementNameIndex(tagname) : curNodeId;
    _errFlag |= (id != curNodeId); // (we seem to not do anything with _errFlag)
    // We should expect the tagname we got to be the same as curNode's element name,
    // but it looks like we may get an upper closing tag, that pop() or AutoClose()
    // below might handle. So, here below, we check that both id and curNodeId match
    // the element id we check for.

    if ( _libRuDocumentToDetect && id == el_div ) {
        // No need to try detecting after we see a closing </DIV>,
        // as the FORM we look for is in the first DIV
        _libRuDocumentToDetect = false;
    }
    if ( _libRuDocumentDetected && id == el_pre ) {
        // Also, if we're about to close the original PRE that we masqueraded
        // as DIV and that has enabled _libRuParseAsPre, reset it.
        // (In Lib.ru books, it seems a PRE is never closed, or only at
        // the end by another PRE where it doesn't matter if we keep that flag.)
        ldomNode * n = _currNode->getElement();
        if ( n->getNodeId() == el_div && n->hasAttribute( attr_ParserHint ) &&
                    n->getAttributeValue( attr_ParserHint ) == U"ParseAsPre" ) {
            _libRuParseAsPre = false;
        }
    }

    if ( id == el_style && curNodeId == el_style )
        _inHeadStyle = false;

    // Parse <link rel="stylesheet">, put the css file link in _stylesheetLinks,
    // they will be added to <body><stylesheet> when we meet <BODY>
    // (duplicated in ldomDocumentWriter::OnTagClose)
    if ( id == el_link && curNodeId == el_link ) { // link node
        ldomNode * n = _currNode->getElement();
        if ( n->getParentNode() && n->getParentNode()->getNodeId() == el_head && n->getAttributeValueLC(attr_rel) == U"stylesheet"
                    && ( n->getAttributeValueLC(attr_type) == U"text/css" || n->getAttributeValueLC(attr_type).empty() ) ) {
            lString32 href = n->getAttributeValue(attr_href);
            lString32 stylesheetFile = LVCombinePaths( _document->getCodeBase(), href );
            CRLog::debug("Internal stylesheet file: %s", LCSTR(stylesheetFile));
            // We no more apply it immediately: it will be when <BODY> is met
            // _document->setDocStylesheetFileName(stylesheetFile);
            // _document->applyDocumentStyleSheet();
            _stylesheetLinks.add(stylesheetFile);
            _stylesheetLinksMediaConditions.add( n->getAttributeValue(attr_media) ); // empty string if no attribute
        }
    }

    // HTML title detection
    if ( id == el_title && curNodeId == el_title && _currNode->_element->getParentNode() &&
                           _currNode->_element->getParentNode()->getNodeId() == el_head ) {
        lString32 s = _currNode->_element->getText();
        s.trim();
        if ( !s.empty() ) {
            // TODO: split authors, title & series
            _document->getProps()->setString( DOC_PROP_TITLE, s );
        }
    }

    #if MATHML_SUPPORT==1
        if ( _currNode->_insideMathML ) {
            if ( _mathMLHelper.handleMathMLtag(this, MATHML_STEP_NODE_CLOSING, id) ) {
                // curnode may have changed
                curNodeId = _currNode->getElement()->getNodeId();
                id = tagname ? _document->getElementNameIndex(tagname) : curNodeId;
                _errFlag |= (id != curNodeId); // (we seem to not do anything with _errFlag)
            }
        }
    #endif

    if (_document->getDOMVersionRequested() >= 20200824) { // A little bit more HTML5 conformance
        if ( _curNodeIsSelfClosing ) { // Internal call (not from XMLParser)
            _currNode = pop( _currNode, id );
            _curNodeIsSelfClosing = false;
        }
        else {
            AutoOpenClosePop( self_closing_tag ? PARSER_STEP_TAG_SELF_CLOSING : PARSER_STEP_TAG_CLOSING, id );
        }
    }
    else {
        //======== START FILTER CODE ============
        AutoClose( curNodeId, false );
        //======== END FILTER CODE ==============
        // save closed element
        // ldomNode * closedElement = _currNode->getElement();
        _currNode = pop( _currNode, id );
            // _currNode is now the parent
    }

    #if MATHML_SUPPORT==1
        if ( _currNode->_insideMathML ) {
            // This may close wrapping mathBoxes
            _mathMLHelper.handleMathMLtag(this, MATHML_STEP_NODE_CLOSED, id);
        }
    #endif

    if ( _currNode ) {
        _flags = _currNode->getFlags();
        if ( _libRuParseAsPre ) {
            // Re-set specific parser flags
            _flags |= TXTFLG_PRE | TXTFLG_PRE_PARA_SPLITTING | TXTFLG_TRIM;
        }
    }

    if ( id==_stopTagId ) {
        //CRLog::trace("stop tag found, stopping...");
        _parser->Stop();
    }
    //logfile << " !c!\n";
}

/// called on text
void ldomDocumentWriterFilter::OnText( const lChar32 * text, int len, lUInt32 flags )
{
    // Accumulate <HEAD><STYLE> content
    if (_inHeadStyle) {
        _headStyleText << lString32(text, len);
        return;
    }

    if (_document->getDOMVersionRequested() >= 20200824) { // A little bit more HTML5 conformance
        // We can get text before any node (it should then have <html><body> emited before it),
        // but we might get spaces between " <html> <head> <title>The title <br>The content".
        // Try to handle that correctly.
        if ( !_bodyTagSeen ) {
            // While not yet in BODY, when in HTML or HEAD, ignore empty
            // text (as non empty text will create BODY)
            if ( !_currNode || _currNode->getElement()->isRoot() ||
                               _currNode->getElement()->getNodeId() == el_html ||
                               _currNode->getElement()->getNodeId() == el_head ) {
                if ( !IsEmptySpace(text, len) ) {
                    // Non-empty text: have implicit HTML or BODY tags created and HEAD closed
                    AutoOpenClosePop( PARSER_STEP_TEXT, 0 );
                }
            }
        }
    }
    //logfile << "lxmlDocumentWriter::OnText() fpos=" << fpos;
    if (_currNode)
    {
        lUInt16 curNodeId = _currNode->getElement()->getNodeId();
        if (_document->getDOMVersionRequested() < 20200824) {
            AutoClose( curNodeId, false );
        }
        if ( (_flags & XML_FLAG_NO_SPACE_TEXT)
             && IsEmptySpace(text, len) && !(flags & TXTFLG_PRE))
             return;
        bool insert_before_last_child = false;
        if (_document->getDOMVersionRequested() >= 20200824) {
            // If we're inserting text while in table sub-elements that
            // don't accept text, have it foster parented
            if ( curNodeId >= el_table && curNodeId <= el_tr && curNodeId != el_caption ) {
                if ( !IsEmptySpace(text, len) ) {
                    if ( CheckAndEnsureFosterParenting(el_NULL) ) {
                        insert_before_last_child = true;
                    }
                }
            }
            if ( _currNode->_insideSVG && !_currNode->_allowText ) {
                // Ensure the specifically unset _allowText when inside SVG
                return;
            }
        }
        else {
            // Previously, text in table sub-elements (only table elements and
            // self-closing elements have _allowText=false) had any text in between
            // table elements dropped (but not elements! with "<table>abc<div>def",
            // "abc" was dropped, but not "def")
            if ( !_currNode->_allowText )
                return;
        }
        #if MATHML_SUPPORT==1
            if ( _currNode->_insideMathML ) {
                lString32 math_text = _mathMLHelper.getMathMLAdjustedText(_currNode->getElement(), text, len);
                if ( !math_text.empty() ) {
                    _mathMLHelper.handleMathMLtag(this, MATHML_STEP_BEFORE_NEW_CHILD, el_NULL);
                    _currNode->onText( math_text.c_str(), math_text.length(), flags, insert_before_last_child );
                }
            }
            else // skip the next checks if we are _insideMathML
        #endif
        if ( !_libRuDocumentDetected ) {
            _currNode->onText( text, len, flags, insert_before_last_child );
        }
        else { // Lib.ru text cleanup
            if ( _libRuParagraphStart ) {
                // Cleanup "Fine HTML": "<br>&nbsp; &nbsp; &nbsp; Viento fuerte, 1950"
                while ( *text==160 && len > 0 ) {
                    text++;
                    len--;
                    while ( *text==' ' && len > 0 ) {
                        text++;
                        len--;
                    }
                }
                _libRuParagraphStart = false;
            }
            // Handle "Lib.ru html" paragraph, parsed from the nearly plaintext
            // by XMLParser with TXTFLG_PRE | TXTFLG_PRE_PARA_SPLITTING | TXTFLG_TRIM
            bool autoPara = flags & TXTFLG_PRE;
            int leftSpace = 0;
            const lChar32 * paraTag = NULL;
            bool isHr = false;
            if ( autoPara ) {
                while ( (*text==' ' || *text=='\t' || *text==160) && len > 0 ) {
                    leftSpace += (*text == '\t') ? 8 : 1;
                    text++;
                    len--;
                }
                paraTag = leftSpace > 8 ? U"h2" : U"p";
                lChar32 ch = 0;
                bool sameCh = true;
                for ( int i=0; i<len; i++ ) {
                    if ( !ch )
                        ch = text[i];
                    // We would need this to have HR work:
                    //   else if ( i == len-1 && text[i] == ' ' ) {
                    //      // Ignore a trailing space we may get
                    //      // Note that some HR might be missed when the
                    //      // "----" directly follows some indented text.
                    //   }
                    // but by fixing it, we'd remove a P and have XPointers
                    // like /html/body/div/p[14]/text().113 reference the wrong P,
                    // so keep doing bad to not mess past highlights...
                    else if ( ch != text[i] ) {
                        sameCh = false;
                        break;
                    }
                }
                if ( !ch )
                    sameCh = false;
                if ( (ch=='-' || ch=='=' || ch=='_' || ch=='*' || ch=='#') && sameCh )
                    isHr = true;
            }
            if ( isHr ) {
                OnTagOpen( NULL, U"hr" );
                OnTagBody();
                OnTagClose( NULL, U"hr" );
            } else if ( len > 0 ) {
                if ( autoPara ) {
                    OnTagOpen( NULL, paraTag );
                    OnTagBody();
                }
                _currNode->onText( text, len, flags, insert_before_last_child );
                if ( autoPara )
                    OnTagClose( NULL, paraTag );
            }
        }
        if ( insert_before_last_child ) {
            // We have no _curFosteredNode to pop, so just restore
            // the previous table node
            _currNode = _curNodeBeforeFostering;
            _curNodeBeforeFostering = NULL;
            _curFosteredNode = NULL;
        }
    }
    //logfile << " !t!\n";
}

ldomDocumentWriterFilter::ldomDocumentWriterFilter(ldomDocument * document, bool headerOnly, const char *** rules )
: ldomDocumentWriter( document, headerOnly )
, _libRuDocumentToDetect(true)
, _libRuDocumentDetected(false)
, _libRuParagraphStart(false)
, _libRuParseAsPre(false)
, _tagBodyCalled(true)
, _htmlTagSeen(false)
, _headTagSeen(false)
, _bodyTagSeen(false)
, _curNodeIsSelfClosing(false)
, _curTagIsIgnored(false)
, _curNodeBeforeFostering(NULL)
, _curFosteredNode(NULL)
, _lastP(NULL)
{
    if (_document->getDOMVersionRequested() >= 20200824) {
        // We're not using the provided rules, but hardcoded ones in AutoOpenClosePop()
        return;
    }
    lUInt16 i;
    for ( i=0; i<MAX_ELEMENT_TYPE_ID; i++ )
        _rules[i] = NULL;
    lUInt16 items[MAX_ELEMENT_TYPE_ID];
    for ( i=0; rules[i]; i++ ) {
        const char ** rule = rules[i];
        lUInt16 j;
        for ( j=0; rule[j] && j<MAX_ELEMENT_TYPE_ID; j++ ) {
            const char * s = rule[j];
            items[j] = _document->getElementNameIndex( lString32(s).c_str() );
        }
        if ( j>=1 ) {
            lUInt16 id = items[0];
            _rules[ id ] = new lUInt16[j];
            for ( int k=0; k<j; k++ ) {
                _rules[id][k] = k==j-1 ? 0 : items[k+1];
            }
        }
    }
}

ldomDocumentWriterFilter::~ldomDocumentWriterFilter()
{
    if (_document->getDOMVersionRequested() >= 20200824) {
        return;
    }
    for ( int i=0; i<MAX_ELEMENT_TYPE_ID; i++ ) {
        if ( _rules[i] )
            delete[] _rules[i];
    }
}

#if BUILD_LITE!=1
static const char * doc_file_magic = "CR3\n";


bool lxmlDocBase::DocFileHeader::serialize( SerialBuf & hdrbuf )
{
    int start = hdrbuf.pos();
    hdrbuf.putMagic( doc_file_magic );
    //CRLog::trace("Serializing render data: %d %d %d %d", render_dx, render_dy, render_docflags, render_style_hash);
    hdrbuf << render_dx << render_dy << render_docflags << render_style_hash << stylesheet_hash << node_displaystyle_hash;

    hdrbuf.putCRC( hdrbuf.pos() - start );

#if 0
    {
        lString8 s;
        s<<"SERIALIZED HDR BUF: ";
        for ( int i=0; i<hdrbuf.pos(); i++ ) {
            char tmp[20];
            sprintf(tmp, "%02x ", hdrbuf.buf()[i]);
            s<<tmp;
        }
        CRLog::trace(s.c_str());
    }
#endif
    return !hdrbuf.error();
}

bool lxmlDocBase::DocFileHeader::deserialize( SerialBuf & hdrbuf )
{
    int start = hdrbuf.pos();
    hdrbuf.checkMagic( doc_file_magic );
    if ( hdrbuf.error() ) {
        CRLog::error("Swap file Magic signature doesn't match");
        return false;
    }
    hdrbuf >> render_dx >> render_dy >> render_docflags >> render_style_hash >> stylesheet_hash >> node_displaystyle_hash;
    //CRLog::trace("Deserialized render data: %d %d %d %d", render_dx, render_dy, render_docflags, render_style_hash);
    hdrbuf.checkCRC( hdrbuf.pos() - start );
    if ( hdrbuf.error() ) {
        CRLog::error("Swap file - header unpack error");
        return false;
    }
    return true;
}
#endif

void tinyNodeCollection::setDocFlag( lUInt32 mask, bool value )
{
    CRLog::debug("setDocFlag(%04x, %s)", mask, value?"true":"false");
    if ( value )
        _docFlags |= mask;
    else
        _docFlags &= ~mask;
}

void tinyNodeCollection::setDocFlags( lUInt32 value )
{
    CRLog::debug("setDocFlags(%04x)", value);
    _docFlags = value;
}

int tinyNodeCollection::getPersistenceFlags()
{
    int format = 2; //getProps()->getIntDef(DOC_PROP_FILE_FORMAT, 0);
    int flag = ( format==2 && getDocFlag(DOC_FLAG_PREFORMATTED_TEXT) ) ? 1 : 0;
    CRLog::trace("getPersistenceFlags() returned %d", flag);
    return flag;
}

void ldomDocument::clear()
{
#if BUILD_LITE!=1
    clearRendBlockCache();
    _rendered = false;
    _urlImageMap.clear();
    _fontList.clear();
    fontMan->UnregisterDocumentFonts(_docIndex);
#endif
    //TODO: implement clear
    //_elemStorage.
}

#if BUILD_LITE!=1
bool ldomDocument::openFromCache( CacheLoadingCallback * formatCallback, LVDocViewCallback * progressCallback )
{
    setCacheFileStale(true);
    if ( !openCacheFile() ) {
        CRLog::info("Cannot open document from cache. Need to read fully");
        clear();
        return false;
    }
    if ( !loadCacheFileContent(formatCallback, progressCallback) ) {
        CRLog::info("Error while loading document content from cache file.");
        clear();
        return false;
    }
#if 0
    LVStreamRef s = LVOpenFileStream("/tmp/test.xml", LVOM_WRITE);
    if ( !s.isNull() )
        saveToStream(s, "UTF8");
#endif
    _mapped = true;
    _rendered = true;
    _just_rendered_from_cache = true;
    _toc_from_cache_valid = true;
    _doc_rendering_hash = _hdr.getRenderingHash();
    // Use cached node_displaystyle_hash as _nodeDisplayStyleHashInitial, as it
    // should be in sync with the DOM stored in the cache
    _nodeDisplayStyleHashInitial = _hdr.node_displaystyle_hash;
    CRLog::info("Initializing _nodeDisplayStyleHashInitial from cache file: %x", _nodeDisplayStyleHashInitial);

    setCacheFileStale(false);
    return true;
}

/// load document cache file content, @see saveChanges()
bool ldomDocument::loadCacheFileContent(CacheLoadingCallback * formatCallback, LVDocViewCallback * progressCallback)
{

    CRLog::trace("ldomDocument::loadCacheFileContent()");
    {
        if (progressCallback) progressCallback->OnLoadFileProgress(5);
        SerialBuf propsbuf(0, true);
        if ( !_cacheFile->read( CBT_PROP_DATA, propsbuf ) ) {
            CRLog::error("Error while reading props data");
            return false;
        }
        getProps()->deserialize( propsbuf );
        if ( propsbuf.error() ) {
            CRLog::error("Cannot decode property table for document");
            return false;
        }

        if ( formatCallback ) {
            int fmt = getProps()->getIntDef(DOC_PROP_FILE_FORMAT_ID,
                    doc_format_fb2);
            if (fmt < doc_format_fb2 || fmt > doc_format_max)
                fmt = doc_format_fb2;
            // notify about format detection, to allow setting format-specific CSS
            formatCallback->OnCacheFileFormatDetected((doc_format_t)fmt);
        }

        if (progressCallback) progressCallback->OnLoadFileProgress(10);
        CRLog::trace("ldomDocument::loadCacheFileContent() - ID data");
        SerialBuf idbuf(0, true);
        if ( !_cacheFile->read( CBT_MAPS_DATA, idbuf ) ) {
            CRLog::error("Error while reading Id data");
            return false;
        }
        deserializeMaps( idbuf );
        if ( idbuf.error() ) {
            CRLog::error("Cannot decode ID table for document");
            return false;
        }

        if (progressCallback) progressCallback->OnLoadFileProgress(15);
        CRLog::trace("ldomDocument::loadCacheFileContent() - page data");
        SerialBuf pagebuf(0, true);
        if ( !_cacheFile->read( CBT_PAGE_DATA, pagebuf ) ) {
            CRLog::error("Error while reading pages data");
            return false;
        }
        pagebuf.swap( _pagesData );
        _pagesData.setPos( 0 );
        LVRendPageList pages;
        pages.deserialize(_pagesData);
        if ( _pagesData.error() ) {
            CRLog::error("Page data deserialization is failed");
            return false;
        }
        CRLog::info("%d pages read from cache file", pages.length());
        //_pagesData.setPos( 0 );

        if (progressCallback) progressCallback->OnLoadFileProgress(20);
        CRLog::trace("ldomDocument::loadCacheFileContent() - embedded font data");
        {
            SerialBuf buf(0, true);
            if ( !_cacheFile->read(CBT_FONT_DATA, buf)) {
                CRLog::error("Error while reading font data");
                return false;
            }
            if (!_fontList.deserialize(buf)) {
                CRLog::error("Error while parsing font data");
                return false;
            }
            registerEmbeddedFonts();
        }

        if (progressCallback) progressCallback->OnLoadFileProgress(25);
        DocFileHeader h = {};
        SerialBuf hdrbuf(0,true);
        if ( !_cacheFile->read( CBT_REND_PARAMS, hdrbuf ) ) {
            CRLog::error("Error while reading header data");
            return false;
        } else if ( !h.deserialize(hdrbuf) ) {
            CRLog::error("Header data deserialization is failed");
            return false;
        }
        _hdr = h;
        CRLog::info("Loaded render properties: styleHash=%x, stylesheetHash=%x, docflags=%x, width=%x, height=%x, nodeDisplayStyleHash=%x",
                _hdr.render_style_hash, _hdr.stylesheet_hash, _hdr.render_docflags, _hdr.render_dx, _hdr.render_dy, _hdr.node_displaystyle_hash);
    }

    if (progressCallback) progressCallback->OnLoadFileProgress(30);
    CRLog::trace("ldomDocument::loadCacheFileContent() - node data");
    if ( !loadNodeData() ) {
        CRLog::error("Error while reading node instance data");
        return false;
    }

    if (progressCallback) progressCallback->OnLoadFileProgress(40);
    CRLog::trace("ldomDocument::loadCacheFileContent() - element storage");
    if ( !_elemStorage.load() ) {
        CRLog::error("Error while loading element data");
        return false;
    }
    if (progressCallback) progressCallback->OnLoadFileProgress(50);
    CRLog::trace("ldomDocument::loadCacheFileContent() - text storage");
    if ( !_textStorage.load() ) {
        CRLog::error("Error while loading text data");
        return false;
    }
    if (progressCallback) progressCallback->OnLoadFileProgress(60);
    CRLog::trace("ldomDocument::loadCacheFileContent() - rect storage");
    if ( !_rectStorage.load() ) {
        CRLog::error("Error while loading rect data");
        return false;
    }
    if (progressCallback) progressCallback->OnLoadFileProgress(70);
    CRLog::trace("ldomDocument::loadCacheFileContent() - node style storage");
    if ( !_styleStorage.load() ) {
        CRLog::error("Error while loading node style data");
        return false;
    }

    if (progressCallback) progressCallback->OnLoadFileProgress(80);
    CRLog::trace("ldomDocument::loadCacheFileContent() - TOC");
    {
        SerialBuf tocbuf(0,true);
        if ( !_cacheFile->read( CBT_TOC_DATA, tocbuf ) ) {
            CRLog::error("Error while reading TOC data");
            return false;
        } else if ( !m_toc.deserialize(this, tocbuf) ) {
            CRLog::error("TOC data deserialization is failed");
            return false;
        }
    }
    if (progressCallback) progressCallback->OnLoadFileProgress(85);
    CRLog::trace("ldomDocument::loadCacheFileContent() - PageMap");
    {
        SerialBuf pagemapbuf(0,true);
        if ( !_cacheFile->read( CBT_PAGEMAP_DATA, pagemapbuf ) ) {
            CRLog::error("Error while reading PageMap data");
            return false;
        } else if ( !m_pagemap.deserialize(this, pagemapbuf) ) {
            CRLog::error("PageMap data deserialization is failed");
            return false;
        }
    }


    if (progressCallback) progressCallback->OnLoadFileProgress(90);
    if ( loadStylesData() ) {
        CRLog::trace("ldomDocument::loadCacheFileContent() - using loaded styles");
        updateLoadedStyles( true );
//        lUInt32 styleHash = calcStyleHash();
//        styleHash = styleHash * 31 + calcGlobalSettingsHash();
//        CRLog::debug("Loaded style hash: %x", styleHash);
//        lUInt32 styleHash = calcStyleHash();
//        CRLog::info("Loaded style hash = %08x", styleHash);
    } else {
        CRLog::trace("ldomDocument::loadCacheFileContent() - style loading failed: will reinit ");
        updateLoadedStyles( false );
    }

    CRLog::trace("ldomDocument::loadCacheFileContent() - completed successfully");
    if (progressCallback) progressCallback->OnLoadFileProgress(95);

#if (USE_ZSTD == 1)
    // NOTE: And now might have been a good place to release ZSTD uncompression resources...
    //       Except not quite... There are roughly four more bursts of ldomUnpack via getElem left...
    //_cacheFile->freeDecompRess();
#endif

    return true;
}

static const char * styles_magic = "CRSTYLES";

#define CHECK_EXPIRATION(s) \
    if ( maxTime.expired() ) { CRLog::info("timer expired while " s); return CR_TIMEOUT; }

/// saves changes to cache file, limited by time interval (can be called again to continue after TIMEOUT)
ContinuousOperationResult ldomDocument::saveChanges( CRTimerUtil & maxTime, LVDocViewCallback * progressCallback )
{
    if ( !_cacheFile )
        return CR_DONE;

    if (progressCallback) progressCallback->OnSaveCacheFileStart();

    if (maxTime.infinite()) {
        _mapSavingStage = 0; // all stages from the beginning
        _cacheFile->setAutoSyncSize(0);
    } else {
        //CRLog::trace("setting autosync");
        _cacheFile->setAutoSyncSize(STREAM_AUTO_SYNC_SIZE);
        //CRLog::trace("setting autosync - done");
    }

    CRLog::trace("ldomDocument::saveChanges(timeout=%d stage=%d)", maxTime.interval(), _mapSavingStage);
    setCacheFileStale(true);

    switch (_mapSavingStage) {
    default:
    case 0:

        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime);
        CHECK_EXPIRATION("flushing of stream")

        persist( maxTime );
        CHECK_EXPIRATION("persisting of node data")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(0);

        // fall through
    case 1:
        _mapSavingStage = 1;
        CRLog::trace("ldomDocument::saveChanges() - element storage");

        if ( !_elemStorage.save(maxTime) ) {
            CRLog::error("Error while saving element data");
            return CR_ERROR;
        }
        CHECK_EXPIRATION("saving element storate")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(10);
        // fall through
    case 2:
        _mapSavingStage = 2;
        CRLog::trace("ldomDocument::saveChanges() - text storage");
        if ( !_textStorage.save(maxTime) ) {
            CRLog::error("Error while saving text data");
            return CR_ERROR;
        }
        CHECK_EXPIRATION("saving text storate")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(20);
        // fall through
    case 3:
        _mapSavingStage = 3;
        CRLog::trace("ldomDocument::saveChanges() - rect storage");

        if ( !_rectStorage.save(maxTime) ) {
            CRLog::error("Error while saving rect data");
            return CR_ERROR;
        }
        CHECK_EXPIRATION("saving rect storate")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(30);
        // fall through
    case 41:
        _mapSavingStage = 41;
        CRLog::trace("ldomDocument::saveChanges() - blob storage data");

        if ( _blobCache.saveToCache(maxTime) == CR_ERROR ) {
            CRLog::error("Error while saving blob storage data");
            return CR_ERROR;
        }
        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime); // intermediate flush
        CHECK_EXPIRATION("saving blob storage data")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(35);
        // fall through
    case 4:
        _mapSavingStage = 4;
        CRLog::trace("ldomDocument::saveChanges() - node style storage");

        if ( !_styleStorage.save(maxTime) ) {
            CRLog::error("Error while saving node style data");
            return CR_ERROR;
        }
        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime); // intermediate flush
        CHECK_EXPIRATION("saving node style storage")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(40);
        // fall through
    case 5:
        _mapSavingStage = 5;
        CRLog::trace("ldomDocument::saveChanges() - misc data");
        {
            SerialBuf propsbuf(4096);
            getProps()->serialize( propsbuf );
            if ( !_cacheFile->write( CBT_PROP_DATA, propsbuf, COMPRESS_MISC_DATA ) ) {
                CRLog::error("Error while saving props data");
                return CR_ERROR;
            }
        }
        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime); // intermediate flush
        CHECK_EXPIRATION("saving props data")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(45);
        // fall through
    case 6:
        _mapSavingStage = 6;
        CRLog::trace("ldomDocument::saveChanges() - ID data");
        {
            SerialBuf idbuf(4096);
            serializeMaps( idbuf );
            if ( !_cacheFile->write( CBT_MAPS_DATA, idbuf, COMPRESS_MISC_DATA ) ) {
                CRLog::error("Error while saving Id data");
                return CR_ERROR;
            }
        }
        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime); // intermediate flush
        CHECK_EXPIRATION("saving ID data")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(50);
        // fall through
    case 7:
        _mapSavingStage = 7;
        if ( _pagesData.pos() ) {
            CRLog::trace("ldomDocument::saveChanges() - page data (%d bytes)", _pagesData.pos());
            if ( !_cacheFile->write( CBT_PAGE_DATA, _pagesData, COMPRESS_PAGES_DATA  ) ) {
                CRLog::error("Error while saving pages data");
                return CR_ERROR;
            }
        } else {
            CRLog::trace("ldomDocument::saveChanges() - no page data");
        }
        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime); // intermediate flush
        CHECK_EXPIRATION("saving page data")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(60);
        // fall through
    case 8:
        _mapSavingStage = 8;

        CRLog::trace("ldomDocument::saveChanges() - node data");
        if ( !saveNodeData() ) {
            CRLog::error("Error while node instance data");
            return CR_ERROR;
        }
        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime); // intermediate flush
        CHECK_EXPIRATION("saving node data")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(70);
        // fall through
    case 9:
        _mapSavingStage = 9;
        CRLog::trace("ldomDocument::saveChanges() - render info");
        {
            SerialBuf hdrbuf(0,true);
            if ( !_hdr.serialize(hdrbuf) ) {
                CRLog::error("Header data serialization is failed");
                return CR_ERROR;
            } else if ( !_cacheFile->write( CBT_REND_PARAMS, hdrbuf, false ) ) {
                CRLog::error("Error while writing header data");
                return CR_ERROR;
            }
        }
        CRLog::info("Saving render properties: styleHash=%x, stylesheetHash=%x, docflags=%x, width=%x, height=%x, nodeDisplayStyleHash=%x",
                    _hdr.render_style_hash, _hdr.stylesheet_hash, _hdr.render_docflags, _hdr.render_dx, _hdr.render_dy, _hdr.node_displaystyle_hash);
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(73);

        CRLog::trace("ldomDocument::saveChanges() - TOC");
        {
            SerialBuf tocbuf(0,true);
            if ( !m_toc.serialize(tocbuf) ) {
                CRLog::error("TOC data serialization is failed");
                return CR_ERROR;
            } else if ( !_cacheFile->write( CBT_TOC_DATA, tocbuf, COMPRESS_TOC_DATA ) ) {
                CRLog::error("Error while writing TOC data");
                return CR_ERROR;
            }
        }
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(76);

        CRLog::trace("ldomDocument::saveChanges() - PageMap");
        {
            SerialBuf pagemapbuf(0,true);
            if ( !m_pagemap.serialize(pagemapbuf) ) {
                CRLog::error("PageMap data serialization is failed");
                return CR_ERROR;
            } else if ( !_cacheFile->write( CBT_PAGEMAP_DATA, pagemapbuf, COMPRESS_PAGEMAP_DATA ) ) {
                CRLog::error("Error while writing PageMap data");
                return CR_ERROR;
            }
        }
        if (!maxTime.infinite())
            _cacheFile->flush(false, maxTime); // intermediate flush
        CHECK_EXPIRATION("saving TOC data")
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(80);
        // fall through
    case 10:
        _mapSavingStage = 10;

        if ( !saveStylesData() ) {
            CRLog::error("Error while writing style data");
            return CR_ERROR;
        }
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(90);
        // fall through
    case 11:
        _mapSavingStage = 11;
        CRLog::trace("ldomDocument::saveChanges() - embedded fonts");
        {
            SerialBuf buf(4096);
            _fontList.serialize(buf);
            if (!_cacheFile->write(CBT_FONT_DATA, buf, COMPRESS_MISC_DATA) ) {
                CRLog::error("Error while saving embedded font data");
                return CR_ERROR;
            }
            CHECK_EXPIRATION("saving embedded fonts")
        }
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(95);
        // fall through
    case 12:
        _mapSavingStage = 12;
        CRLog::trace("ldomDocument::saveChanges() - flush");
        {
            CRTimerUtil infinite;
            if ( !_cacheFile->flush(true, infinite) ) {
                CRLog::error("Error while updating index of cache file");
                return CR_ERROR;
            }
            CHECK_EXPIRATION("flushing")
        }
        if (progressCallback) progressCallback->OnSaveCacheFileProgress(100);
        // fall through
    case 13:
        _mapSavingStage = 13;
        setCacheFileStale(false);
    }
    CRLog::trace("ldomDocument::saveChanges() - done");
    if (progressCallback) progressCallback->OnSaveCacheFileEnd();

#if (USE_ZSTD == 1)
    // And now should be a good place to release ZSTD compression resources...
    _cacheFile->freeCompRess();
#endif

    return CR_DONE;
}

/// save changes to cache file, @see loadCacheFileContent()
bool ldomDocument::saveChanges()
{
    if ( !_cacheFile )
        return true;
    CRLog::debug("ldomDocument::saveChanges() - infinite");
    CRTimerUtil timerNoLimit;
    ContinuousOperationResult res = saveChanges(timerNoLimit);
    return res!=CR_ERROR;
}

bool tinyNodeCollection::saveStylesData()
{
    SerialBuf stylebuf(0, true);
    lUInt32 stHash = _ua_stylesheet.getHash();
    LVArray<css_style_ref_t> * list = _styles.getIndex();
    stylebuf.putMagic(styles_magic);
    stylebuf << stHash;
    stylebuf << (lUInt32)list->length(); // index
    for ( int i=0; i<list->length(); i++ ) {
        css_style_ref_t rec = list->get(i);
        if ( !rec.isNull() ) {
            stylebuf << (lUInt32)i; // index
            rec->serialize( stylebuf ); // style
        }
    }
    stylebuf << (lUInt32)0; // index=0 is end list mark
    stylebuf.putMagic(styles_magic);
    delete list;
    if ( stylebuf.error() )
        return false;
    CRLog::trace("Writing style data: %d bytes", stylebuf.pos());
    if ( !_cacheFile->write( CBT_STYLE_DATA, stylebuf, COMPRESS_STYLE_DATA) ) {
        return false;
    }
    return !stylebuf.error();
}

bool tinyNodeCollection::loadStylesData()
{
    SerialBuf stylebuf(0, true);
    if ( !_cacheFile->read( CBT_STYLE_DATA, stylebuf ) ) {
        CRLog::error("Error while reading style data");
        return false;
    }
    lUInt32 stHash = 0;
    lInt32 len = 0;

    // lUInt32 myHash = _stylesheet.getHash();
    // When loading from cache, this stylesheet was built with the
    // initial element name ids, which may have been replaced by
    // the one restored from the cache. So, its hash may be different
    // from the one we're going to load from cache.
    // This is not a failure, but a sign the stylesheet will have
    // to be regenerated (later, no need for it currently as we're
    // loading previously applied style data): this will be checked
    // in checkRenderContext() when comparing a combo hash
    // against _hdr.stylesheet_hash fetched from the cache.

    //LVArray<css_style_ref_t> * list = _styles.getIndex();
    stylebuf.checkMagic(styles_magic);
    stylebuf >> stHash;
    // Don't check for this:
    // if ( stHash != myHash ) {
    //     CRLog::info("tinyNodeCollection::loadStylesData() - stylesheet hash is changed: skip loading styles");
    //     return false;
    // }
    stylebuf >> len; // index
    if ( stylebuf.error() )
        return false;
    LVArray<css_style_ref_t> list(len, css_style_ref_t());
    for ( int i=0; i<list.length(); i++ ) {
        lUInt32 index = 0;
        stylebuf >> index; // index
        if ( index<=0 || (int)index>=len || stylebuf.error() )
            break;
        css_style_ref_t rec( new css_style_rec_t() );
        if ( !rec->deserialize(stylebuf) )
            break;
        list.set( index, rec );
    }
    stylebuf.checkMagic(styles_magic);
    if ( stylebuf.error() )
        return false;

    CRLog::trace("Setting style data: %d bytes", stylebuf.size());
    _styles.setIndex( list );

    return !stylebuf.error();
}

lUInt32 tinyNodeCollection::calcStyleHash(bool already_rendered, lUInt32 force_node_style_hash)
{
    if ( force_node_style_hash ) {
        // When partially rerendered/rerendering, as some nodes subtress can change style, we use
        // this static value, resetting any 0 that may have been set when styles did change
        _nodeStyleHash = force_node_style_hash;
    }
    CRLog::debug("calcStyleHash start");
//    int maxlog = 20;
    lUInt32 res = 0; //_elemCount;
    lUInt32 globalHash = calcGlobalSettingsHash(getFontContextDocIndex(), already_rendered);
    lUInt32 docFlags = getDocFlags();
    //CRLog::info("Calculating style hash...  elemCount=%d, globalHash=%08x, docFlags=%08x", _elemCount, globalHash, docFlags);
    if (_nodeStyleHash) {
        // Re-use saved _nodeStyleHash if it has not been invalidated,
        // as the following loop can be expensive
        res = _nodeStyleHash;
        CRLog::debug("  using saved _nodeStyleHash %x", res);
    }
    else {
        // We also compute _nodeDisplayStyleHash from each node style->display. It
        // may not change as often as _nodeStyleHash, but if it does, it means
        // some nodes switched between 'block' and 'inline', and that some autoBoxing
        // that may have been added should no more be in the DOM for a correct
        // rendering: in that case, the user will have to reload the document, and
        // we should invalidate the cache so a new correct DOM is build on load.
        _nodeDisplayStyleHash = 0;

        int count = ((_elemCount+TNC_PART_LEN-1) >> TNC_PART_SHIFT);
        for ( int i=0; i<count; i++ ) {
            int offs = i*TNC_PART_LEN;
            int sz = TNC_PART_LEN;
            if ( offs + sz > _elemCount+1 ) {
                sz = _elemCount+1 - offs;
            }
            ldomNode * buf = _elemList[i];
            if ( !buf ) continue; // avoid clang-tidy warning
            for ( int j=0; j<sz; j++ ) {
                if ( buf[j].isElement() ) {
                    css_style_ref_t style = buf[j].getStyle();
                    lUInt32 sh = calcHash( style );
                    res = res * 31 + sh;
                    if (!style.isNull()) {
                        _nodeDisplayStyleHash = _nodeDisplayStyleHash * 31 + style.get()->display;
                        // Also account in this hash if this node is "white_space: pre" or alike.
                        // If white_space changes from/to "pre"-like to/from "normal"-like,
                        // the document will need to be reloaded so that the HTML text parts
                        // are parsed according the the PRE/not-PRE rules
                        if (style.get()->white_space >= css_ws_pre_line)
                            _nodeDisplayStyleHash += 29;
                        // Also account for style->float_, as it should create/remove new floatBox
                        // elements wrapping floats when toggling BLOCK_RENDERING_ENHANCED
                        if (style.get()->float_ > css_f_none)
                            _nodeDisplayStyleHash += 123;
                        // printf("h idx=%d id=%s d:%d w:%d\n", buf[j].getDataIndex(), LCSTR(buf[j].getNodeName()), style.get()->display, style.get()->white_space);
                    }
                    // else { printf("h idx=%d id=%s style is null\n", buf[j].getDataIndex(), LCSTR(buf[j].getNodeName())); }
                    //printf("element %d %d style hash: %x\n", i, j, sh);
                    LVFontRef font = buf[j].getFont();
                    lUInt32 fh = calcHash( font );
                    // printf("h idx=%d id=%s sh:%x fh:%x\n", buf[j].getDataIndex(), LCSTR(buf[j].getNodeName()), sh, fh);
                    res = res * 31 + fh;
                    //printf("element %d %d font hash: %x\n", i, j, fh);
//                    if ( maxlog>0 && sh==0 ) {
//                        style = buf[j].getStyle();
//                        CRLog::trace("[%06d] : s=%08x f=%08x  res=%08x", offs+j, sh, fh, res);
//                        maxlog--;
//                    }
                }
            }
        }
        // Ensure a hash change if we wanted to box some elements, but couldn't
        // because of the presence of a cache file
        if ( _boxingWishedButPreventedByCache )
            _nodeDisplayStyleHash += 79;
        // printf("done %x %x\n", res, _nodeDisplayStyleHash);

        CRLog::debug("  COMPUTED _nodeStyleHash %x", res);
        _nodeStyleHash = res;
        CRLog::debug("  COMPUTED _nodeDisplayStyleHash %x (initial: %x)", _nodeDisplayStyleHash, _nodeDisplayStyleHashInitial);
    }
    CRLog::info("Calculating style hash...  elemCount=%d, globalHash=%08x, docFlags=%08x, nodeStyleHash=%08x", _elemCount, globalHash, docFlags, res);
    res = res * 31 + _imgScalingOptions.getHash();
    res = res * 31 + _spaceWidthScalePercent;
    res = res * 31 + _minSpaceCondensingPercent;
    res = res * 31 + _unusedSpaceThresholdPercent;
    res = res * 31 + _cjkWidthScalePercent;

    // _maxAddedLetterSpacingPercent does not need to be accounted, as, working
    // only on a laid out line, it does not need a re-rendering, but just
    // a _renderedBlockCache.clear() to reformat paragraphs and have the
    // word re-positioned (the paragraphs width & height do not change)

    // Hanging punctuation does not need to trigger a re-render, as
    // it's now ensured by alignLine() and won't change paragraphs height.
    // We just need to _renderedBlockCache.clear() when it changes.
    // if ( _hangingPunctuationEnabled )
    //     res = res * 75 + 1761;

    res = res * 31 + _renderBlockRenderingFlags;
    res = res * 31 + _interlineScaleFactor;

    res = (res * 31 + globalHash) * 31 + docFlags;
//    CRLog::info("Calculated style hash = %08x", res);
    CRLog::debug("calcStyleHash done");
    // printf("end %x %x\n", res, _nodeDisplayStyleHash);
    return res;
}

static void validateChild( ldomNode * node )
{
    // DEBUG TEST
    if ( !node->isRoot() && node->getParentNode()->getChildIndex( node->getDataIndex() )<0 ) {
        CRLog::error("Invalid parent->child relation for nodes %d->%d", node->getParentNode()->getDataIndex(), node->getParentNode()->getDataIndex() );
    }
}

/// called on document loading end
bool tinyNodeCollection::validateDocument()
{
    ((ldomDocument*)this)->getRootNode()->recurseElements(validateChild);
    int count = ((_elemCount+TNC_PART_LEN-1) >> TNC_PART_SHIFT);
    bool res = true;
    for ( int i=0; i<count; i++ ) {
        int offs = i*TNC_PART_LEN;
        int sz = TNC_PART_LEN;
        if ( offs + sz > _elemCount+1 ) {
            sz = _elemCount+1 - offs;
        }
        ldomNode * buf = _elemList[i];
        for ( int j=0; j<sz; j++ ) {
            buf[j].setDocumentIndex( _docIndex );
            if ( buf[j].isElement() ) {
                lUInt16 style = getNodeStyleIndex( buf[j]._handle._dataIndex );
                lUInt16 font = getNodeFontIndex( buf[j]._handle._dataIndex );;
                if ( !style ) {
                    if ( !buf[j].isRoot() ) {
                        CRLog::error("styleId=0 for node <%s> %d", LCSTR(buf[j].getNodeName()), buf[j].getDataIndex());
                        res = false;
                    }
                } else if ( _styles.get(style).isNull() ) {
                    CRLog::error("styleId!=0, but absent in cache for node <%s> %d", LCSTR(buf[j].getNodeName()), buf[j].getDataIndex());
                    res = false;
                }
                if ( !font ) {
                    if ( !buf[j].isRoot() ) {
                        CRLog::error("fontId=0 for node <%s>", LCSTR(buf[j].getNodeName()));
                        res = false;
                    }
                } else if ( _fonts.get(font).isNull() ) {
                    CRLog::error("fontId!=0, but absent in cache for node <%s>", LCSTR(buf[j].getNodeName()));
                    res = false;
                }
            }
        }
    }
    return res;
}

bool tinyNodeCollection::updateLoadedStyles( bool enabled )
{
    int count = ((_elemCount+TNC_PART_LEN-1) >> TNC_PART_SHIFT);
    bool res = true;
    LVArray<css_style_ref_t> * list = _styles.getIndex();

    _fontMap.clear(); // style index to font index
    int currentDocFragmentIdx = -1; // tracked below as we cross DocFragment boundaries, in document order

    for ( int i=0; i<count; i++ ) {
        int offs = i*TNC_PART_LEN;
        int sz = TNC_PART_LEN;
        if ( offs + sz > _elemCount+1 ) {
            sz = _elemCount+1 - offs;
        }
        ldomNode * buf = _elemList[i];
        for ( int j=0; j<sz; j++ ) {
            buf[j].setDocumentIndex( _docIndex );
            if ( buf[j].isElement() ) {
                // Each DocFragment may declare @font-face rules scoped to itself.
                // Clear the style→font cache at each boundary so nodes in later
                // DocFragments re-resolve against their own DocFragment's font scope
                // rather than reusing a resolution from a prior DocFragment.
                if ( buf[j].getNodeId() == el_DocFragment ) {
                    _fontMap.clear();
                    currentDocFragmentIdx = (int)buf[j].getNodeIndex();
                }
                lUInt16 style = getNodeStyleIndex( buf[j]._handle._dataIndex );
                if ( enabled && style!=0 ) {
                    css_style_ref_t s = list->get( style );
                    if ( !s.isNull() ) {
                        lUInt16 fntIndex = _fontMap.get( style );
                        if ( fntIndex==0 ) {
                            LVFontRef fnt = getFont(&buf[j], s.get(), getFontContextDocIndex(), currentDocFragmentIdx);
                            fntIndex = (lUInt16)_fonts.cache( fnt );
                            if ( fnt.isNull() ) {
                                CRLog::error("font not found for style!");
                            } else {
                                _fontMap.set(style, fntIndex);
                            }
                        } else {
                            _fonts.addIndexRef( fntIndex );
                        }
                        if ( fntIndex<=0 ) {
                            CRLog::error("font caching failed for style!");
                            res = false;
                        } else {
                            setNodeFontIndex( buf[j]._handle._dataIndex, fntIndex );
                            //buf[j]._data._pelem._fontIndex = fntIndex;
                        }
                    } else {
                        CRLog::error("Loaded style index %d not found in style collection", (int)style);
                        setNodeFontIndex( buf[j]._handle._dataIndex, 0 );
                        setNodeStyleIndex( buf[j]._handle._dataIndex, 0 );
//                        buf[j]._data._pelem._styleIndex = 0;
//                        buf[j]._data._pelem._fontIndex = 0;
                        res = false;
                    }
                } else {
                    setNodeFontIndex( buf[j]._handle._dataIndex, 0 );
                    setNodeStyleIndex( buf[j]._handle._dataIndex, 0 );
//                    buf[j]._data._pelem._styleIndex = 0;
//                    buf[j]._data._pelem._fontIndex = 0;
                }
            }
        }
    }
#ifdef TODO_INVESTIGATE
    if ( enabled && res) {
        //_styles.setIndex( *list );
        // correct list reference counters

        for ( int i=0; i<list->length(); i++ ) {
            if ( !list->get(i).isNull() ) {
                // decrease reference counter
                // TODO:
                //_styles.release( list->get(i) );
            }
        }
    }
#endif
    delete list;
//    getRootNode()->setFont( _def_font );
//    getRootNode()->setStyle( _def_style );
    _nodeStyleHash = 0;
    return res;
}

/// swaps to cache file or saves changes, limited by time interval
ContinuousOperationResult ldomDocument::swapToCache( CRTimerUtil & maxTime )
{
    CRLog::trace("ldomDocument::swapToCache entered");
    if ( _maperror )
        return CR_ERROR;
    if ( !_mapped ) {
        CRLog::trace("ldomDocument::swapToCache creating cache file");
        if ( !createCacheFile() ) {
            CRLog::error("ldomDocument::swapToCache: failed: cannot create cache file");
            _maperror = true;
            return CR_ERROR;
        }
    }
    _mapped = true;
    if (!maxTime.infinite()) {
        CRLog::info("Cache file is created, but document saving is postponed");
        return CR_TIMEOUT;
    }
    ContinuousOperationResult res = saveChanges(maxTime);
    if ( res==CR_ERROR )
    {
        CRLog::error("Error while saving changes to cache file");
        _maperror = true;
        return CR_ERROR;
    }
    CRLog::info("Successfully saved document to cache file: %dK", _cacheFile->getSize()/1024 );
    return res;
}

/// saves recent changes to mapped file
ContinuousOperationResult ldomDocument::updateMap(CRTimerUtil & maxTime, LVDocViewCallback * progressCallback)
{
    if ( !_cacheFile || !_mapped ) {
        CRLog::info("No cache file or not mapped");
        return CR_DONE;
    }

    if ( _cacheFileLeaveAsDirty ) {
        CRLog::info("Requested to set cache file as dirty without any update");
        _cacheFile->setDirtyFlag(true);
        return CR_DONE;
    }

    if ( !_cacheFileStale) {
        CRLog::info("No change, cache file update not needed");
        return CR_DONE;
    }
    CRLog::info("Updating cache file");

    ContinuousOperationResult res = saveChanges(maxTime, progressCallback); // NOLINT: Call to virtual function during destruction
    if ( res==CR_ERROR ) {
        CRLog::error("Error while saving changes to cache file");
        return CR_ERROR;
    }

    if ( res==CR_DONE ) {
        CRLog::info("Cache file updated successfully");
        dumpStatistics();
    }
    return res;
}

#endif

static const char * doccache_magic = "CoolReader3 Document Cache Directory Index\nV1.01\n";

/// document cache
class ldomDocCacheImpl : public ldomDocCache
{
    lString32 _cacheDir;
    lvsize_t _maxSize;
    lUInt32 _oldStreamSize;
    lUInt32 _oldStreamCRC;

    struct FileItem {
        lString32 filename;
        lUInt32 size;
    };
    LVPtrVector<FileItem> _files;
public:
    ldomDocCacheImpl( lString32 cacheDir, lvsize_t maxSize )
        : _cacheDir( cacheDir ), _maxSize( maxSize ), _oldStreamSize(0), _oldStreamCRC(0)
    {
        LVAppendPathDelimiter( _cacheDir );
        CRLog::trace("ldomDocCacheImpl(%s maxSize=%d)", LCSTR(_cacheDir), (int)maxSize);
    }

    bool writeIndex()
    {
        lString32 filename = _cacheDir + "cr3cache.inx";
        if (_oldStreamSize == 0)
        {
            LVStreamRef oldStream = LVOpenFileStream(filename.c_str(), LVOM_READ);
            if (!oldStream.isNull()) {
                _oldStreamSize = (lUInt32)oldStream->GetSize();
                _oldStreamCRC = (lUInt32)oldStream->getcrc32();
            }
        }

        // fill buffer
        SerialBuf buf( 16384, true );
        buf.putMagic( doccache_magic );
        lUInt32 start = buf.pos();
        int count = _files.length();
        buf << (lUInt32)count;
        for ( int i=0; i<count && !buf.error(); i++ ) {
            FileItem * item = _files[i];
            buf << item->filename;
            buf << item->size;
            CRLog::trace("cache item: %s %d", LCSTR(item->filename), (int)item->size);
        }
        buf.putCRC( buf.pos() - start );
        if ( buf.error() )
            return false;
        lUInt32 newCRC = buf.getCRC();
        lUInt32 newSize = buf.pos();

        // check to avoid rewritting of identical file
        if (newCRC != _oldStreamCRC || newSize != _oldStreamSize) {
            // changed: need to write
            CRLog::trace("Writing cache index");
            LVStreamRef stream = LVOpenFileStream(filename.c_str(), LVOM_WRITE);
            if ( !stream )
                return false;
            if ( stream->Write( buf.buf(), buf.pos(), NULL )!=LVERR_OK )
                return false;
            _oldStreamCRC = newCRC;
            _oldStreamSize = newSize;
        }
        return true;
    }

    bool readIndex(  )
    {
        lString32 filename = _cacheDir + "cr3cache.inx";
        // read index
        lUInt32 totalSize = 0;
        LVStreamRef instream = LVOpenFileStream( filename.c_str(), LVOM_READ );
        if ( !instream.isNull() ) {
            LVStreamBufferRef sb = instream->GetReadBuffer(0, instream->GetSize() );
            if ( !sb )
                return false;
            SerialBuf buf( sb->getReadOnly(), sb->getSize() );
            if ( !buf.checkMagic( doccache_magic ) ) {
                CRLog::error("wrong cache index file format");
                return false;
            }

            lUInt32 start = buf.pos();
            lUInt32 count;
            buf >> count;
            for (lUInt32 i=0; i < count && !buf.error(); i++) {
                FileItem * item = new FileItem();
                _files.add( item );
                buf >> item->filename;
                buf >> item->size;
                CRLog::trace("cache %d: %s [%d]", i, UnicodeToUtf8(item->filename).c_str(), (int)item->size );
                totalSize += item->size;
            }
            if ( !buf.checkCRC( buf.pos() - start ) ) {
                CRLog::error("CRC32 doesn't match in cache index file");
                return false;
            }

            if ( buf.error() )
                return false;

            CRLog::info( "Document cache index file read ok, %d files in cache, %d bytes", _files.length(), totalSize );
            return true;
        } else {
            CRLog::error( "Document cache index file cannot be read" );
            return false;
        }
    }

    /// remove all .cr3 files which are not listed in index
    bool removeExtraFiles( )
    {
        LVContainerRef container;
        container = LVOpenDirectory( _cacheDir.c_str(), U"*.cr3" );
        if ( container.isNull() ) {
            if ( !LVCreateDirectory( _cacheDir ) ) {
                CRLog::error("Cannot create directory %s", UnicodeToUtf8(_cacheDir).c_str() );
                return false;
            }
            container = LVOpenDirectory( _cacheDir.c_str(), U"*.cr3" );
            if ( container.isNull() ) {
                CRLog::error("Cannot open directory %s", UnicodeToUtf8(_cacheDir).c_str() );
                return false;
            }
        }
        for ( int i=0; i<container->GetObjectCount(); i++ ) {
            const LVContainerItemInfo * item = container->GetObjectInfo( i );
            if ( !item->IsContainer() ) {
                lString32 fn = item->GetName();
                if ( !fn.endsWith(".cr3") )
                    continue;
                if ( findFileIndex(fn)<0 ) {
                    // delete file
                    CRLog::info("Removing cache file not specified in index: %s", UnicodeToUtf8(fn).c_str() );
                    if ( !LVDeleteFile( _cacheDir + fn ) ) {
                        CRLog::error("Error while removing cache file not specified in index: %s", UnicodeToUtf8(fn).c_str() );
                    }
                }
            }
        }
        return true;
    }

    // remove all extra files to add new one of specified size
    bool reserve( lvsize_t allocSize )
    {
        bool res = true;
        // remove extra files specified in list
        lvsize_t dirsize = allocSize;
        for ( int i=0; i<_files.length(); ) {
            if ( LVFileExists( _cacheDir + _files[i]->filename ) ) {
                if ( (i>0 || allocSize>0) && dirsize+_files[i]->size > _maxSize ) {
                    if ( LVDeleteFile( _cacheDir + _files[i]->filename ) ) {
                        _files.erase(i, 1);
                    } else {
                        CRLog::error("Cannot delete cache file %s", UnicodeToUtf8(_files[i]->filename).c_str() );
                        dirsize += _files[i]->size;
                        res = false;
                        i++;
                    }
                } else {
                    dirsize += _files[i]->size;
                    i++;
                }
            } else {
                CRLog::error("File %s is found in cache index, but does not exist", UnicodeToUtf8(_files[i]->filename).c_str() );
                _files.erase(i, 1);
            }
        }
        return res;
    }

    int findFileIndex( lString32 filename )
    {
        for ( int i=0; i<_files.length(); i++ ) {
            if ( _files[i]->filename == filename )
                return i;
        }
        return -1;
    }

    bool moveFileToTop( lString32 filename, lUInt32 size )
    {
        int index = findFileIndex( filename );
        if ( index<0 ) {
            FileItem * item = new FileItem();
            item->filename = filename;
            item->size = size;
            _files.insert( 0, item );
        } else {
            _files.move( 0, index );
            _files[0]->size = size;
        }
        return writeIndex();
    }

    bool init()
    {
        CRLog::info("Initialize document cache in directory %s", UnicodeToUtf8(_cacheDir).c_str() );
        // read index
        if ( readIndex(  ) ) {
            // read successfully
            // remove files not specified in list
            removeExtraFiles( );
        } else {
            if ( !LVCreateDirectory( _cacheDir ) ) {
                CRLog::error("Document Cache: cannot create cache directory %s, disabling cache", UnicodeToUtf8(_cacheDir).c_str() );
                return false;
            }
            _files.clear();

        }
        reserve(0);
        if ( !writeIndex() )
            return false; // cannot write index: read only?
        return true;
    }

    /// remove all files
    bool clear()
    {
        for ( int i=0; i<_files.length(); i++ )
            LVDeleteFile( _cacheDir + _files[i]->filename );
        _files.clear();
        return writeIndex();
    }

    // dir/filename.{crc32}.cr3
    lString32 makeFileName( lString32 filename, lUInt32 crc, lUInt32 docFlags )
    {
        lString32 fn;
        lString8 filename8 = UnicodeToTranslit(filename);
        bool lastUnderscore = false;
        int goodCount = 0;
        int badCount = 0;
        for (int i = 0; i < filename8.length(); i++) {
            lChar32 ch = filename8[i];

            if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-') {
                fn << ch;
                lastUnderscore = false;
                goodCount++;
            } else {
                if (!lastUnderscore) {
                    fn << U"_";
                    lastUnderscore = true;
                }
                badCount++;
            }
        }
        if (goodCount < 2 || badCount > goodCount * 2)
            fn << "_noname";
        if (fn.length() > 25)
            fn = fn.substr(0, 12) + "-" + fn.substr(fn.length()-12, 12);
        char s[16];
        sprintf(s, ".%08x.%d.cr3", (unsigned)crc, (int)docFlags);
        return fn + lString32( s ); //_cacheDir +
    }

    /// open existing cache file stream
    LVStreamRef openExisting( lString32 filename, lUInt32 crc, lUInt32 docFlags, lString32 &cachePath )
    {
        lString32 fn = makeFileName( filename, crc, docFlags );
        CRLog::debug("ldomDocCache::openExisting(%s)", LCSTR(fn));
        // Try filename with ".keep" extension (that a user can manually add
        // to a .cr3 cache file, for it to no more be maintained by crengine
        // in its index, thus not subject to _maxSize enforcement, so sure
        // to not be deleted by crengine)
        lString32 fn_keep = _cacheDir + fn + ".keep";
        if ( LVFileExists(fn_keep) ) {
            LVStreamRef stream = LVOpenFileStream( fn_keep.c_str(), LVOM_APPEND|LVOM_FLAG_SYNC );
            if ( !stream.isNull() ) {
                CRLog::info( "ldomDocCache::openExisting - opening user renamed cache file %s", UnicodeToUtf8(fn_keep).c_str() );
                cachePath = fn_keep;
#if ENABLED_BLOCK_WRITE_CACHE
                stream = LVCreateBlockWriteStream( stream, WRITE_CACHE_BLOCK_SIZE, WRITE_CACHE_BLOCK_COUNT );
#endif
                return stream;
            }
        }
        LVStreamRef res;
        if ( findFileIndex( fn ) < 0 ) {
            CRLog::error( "ldomDocCache::openExisting - File %s is not found in cache index", UnicodeToUtf8(fn).c_str() );
            return res;
        }
        lString32 pathname = _cacheDir + fn;
        res = LVOpenFileStream( pathname.c_str(), LVOM_APPEND|LVOM_FLAG_SYNC );
        if ( !res ) {
            CRLog::error( "ldomDocCache::openExisting - File %s is listed in cache index, but cannot be opened", UnicodeToUtf8(fn).c_str() );
            return res;
        }
        cachePath = pathname;

#if ENABLED_BLOCK_WRITE_CACHE
        res = LVCreateBlockWriteStream( res, WRITE_CACHE_BLOCK_SIZE, WRITE_CACHE_BLOCK_COUNT );
#if TEST_BLOCK_STREAM

        LVStreamRef stream2 = LVOpenFileStream( (_cacheDir + fn + "_c").c_str(), LVOM_APPEND );
        if ( !stream2 ) {
            CRLog::error( "ldomDocCache::openExisting - file %s is cannot be created", UnicodeToUtf8(fn).c_str() );
            return stream2;
        }
        res = LVCreateCompareTestStream(res, stream2);
#endif
#endif

        lUInt32 fileSize = (lUInt32) res->GetSize();
        moveFileToTop( fn, fileSize );
        return res;
    }

    /// create new cache file
    LVStreamRef createNew( lString32 filename, lUInt32 crc, lUInt32 docFlags, lUInt32 fileSize, lString32 &cachePath )
    {
        lString32 fn = makeFileName( filename, crc, docFlags );
        LVStreamRef res;
        lString32 pathname = _cacheDir + fn;
        // If this cache filename exists with a ".keep" extension (manually
        // added by the user), and we were going to create a new one (because
        // this .keep is invalid, or cache file format version has changed),
        // remove it and create the new one with this same .keep extension,
        // so it stays (as wished by the user) not maintained by crengine.
        lString32 fn_keep = pathname + ".keep";
        if ( LVFileExists( fn_keep ) ) {
            LVDeleteFile( pathname ); // delete .cr3 if any
            LVDeleteFile( fn_keep ); // delete invalid .cr3.keep
            LVStreamRef stream = LVOpenFileStream( fn_keep.c_str(), LVOM_APPEND|LVOM_FLAG_SYNC );
            if ( !stream.isNull() ) {
                CRLog::info( "ldomDocCache::createNew - re-creating user renamed cache file %s", UnicodeToUtf8(fn_keep).c_str() );
                cachePath = fn_keep;
#if ENABLED_BLOCK_WRITE_CACHE
                stream = LVCreateBlockWriteStream( stream, WRITE_CACHE_BLOCK_SIZE, WRITE_CACHE_BLOCK_COUNT );
#endif
                return stream;
            }
        }
        if ( findFileIndex( pathname ) >= 0 )
            LVDeleteFile( pathname );
        reserve( fileSize/10 );
        //res = LVMapFileStream( (_cacheDir+fn).c_str(), LVOM_APPEND, fileSize );
        LVDeleteFile( pathname ); // try to delete, ignore errors
        res = LVOpenFileStream( pathname.c_str(), LVOM_APPEND|LVOM_FLAG_SYNC );
        if ( !res ) {
            CRLog::error( "ldomDocCache::createNew - file %s is cannot be created", UnicodeToUtf8(fn).c_str() );
            return res;
        }
        cachePath = pathname;
#if ENABLED_BLOCK_WRITE_CACHE
        res = LVCreateBlockWriteStream( res, WRITE_CACHE_BLOCK_SIZE, WRITE_CACHE_BLOCK_COUNT );
#if TEST_BLOCK_STREAM
        LVStreamRef stream2 = LVOpenFileStream( (pathname+U"_c").c_str(), LVOM_APPEND );
        if ( !stream2 ) {
            CRLog::error( "ldomDocCache::createNew - file %s is cannot be created", UnicodeToUtf8(fn).c_str() );
            return stream2;
        }
        res = LVCreateCompareTestStream(res, stream2);
#endif
#endif
        moveFileToTop( fn, fileSize );
        return res;
    }

    virtual ~ldomDocCacheImpl()
    {
    }
};

static ldomDocCacheImpl * _cacheInstance = NULL;

bool ldomDocCache::init( lString32 cacheDir, lvsize_t maxSize )
{
    if ( _cacheInstance )
        delete _cacheInstance;
    CRLog::info("Initialize document cache at %s (max size = %d)", UnicodeToUtf8(cacheDir).c_str(), (int)maxSize );
    _cacheInstance = new ldomDocCacheImpl( cacheDir, maxSize );
    if ( !_cacheInstance->init() ) {
        delete _cacheInstance;
        _cacheInstance = NULL;
        return false;
    }
    return true;
}

bool ldomDocCache::close()
{
    if ( !_cacheInstance )
        return false;
    delete _cacheInstance;
    _cacheInstance = NULL;
    return true;
}

/// open existing cache file stream
LVStreamRef ldomDocCache::openExisting( lString32 filename, lUInt32 crc, lUInt32 docFlags, lString32 &cachePath )
{
    if ( !_cacheInstance )
        return LVStreamRef();
    return _cacheInstance->openExisting( filename, crc, docFlags, cachePath );
}

/// create new cache file
LVStreamRef ldomDocCache::createNew( lString32 filename, lUInt32 crc, lUInt32 docFlags, lUInt32 fileSize, lString32 &cachePath )
{
    if ( !_cacheInstance )
        return LVStreamRef();
    return _cacheInstance->createNew( filename, crc, docFlags, fileSize, cachePath );
}

/// delete all cache files
bool ldomDocCache::clear()
{
    if ( !_cacheInstance )
        return false;
    return _cacheInstance->clear();
}

/// returns true if cache is enabled (successfully initialized)
bool ldomDocCache::enabled()
{
    return _cacheInstance!=NULL;
}

//void calcStyleHash( ldomNode * node, lUInt32 & value )
//{
//    if ( !node )
//        return;
//
//    if ( node->isText() || node->getRendMethod()==erm_invisible ) {
//        value = value * 75 + 1673251;
//        return; // don't go through invisible nodes
//    }
//
//    css_style_ref_t style = node->getStyle();
//    font_ref_t font = node->getFont();
//    lUInt32 styleHash = (!style) ? 4324324 : calcHash( style );
//    lUInt32 fontHash = (!font) ? 256371 : calcHash( font );
//    value = (value*75 + styleHash) * 75 + fontHash;
//
//    int cnt = node->getChildCount();
//    for ( int i=0; i<cnt; i++ ) {
//        calcStyleHash( node->getChildNode(i), value );
//    }
//}


#if BUILD_LITE!=1

/// save document formatting parameters after render
void ldomDocument::updateRenderContext()
{
    int dx = _page_width;
    int dy = _page_height;
    _nodeStyleHash = 0; // force recalculation by calcStyleHash()
    lUInt32 styleHash = calcStyleHash(_rendered, _partial_rerendering_fake_node_style_hash);
    lUInt32 stylesheetHash = (((_ua_stylesheet.getHash() * 31) + calcHash(_def_style))*31 + calcHash(_def_font))*31 + getFontFamilyFontsHash();
    //calcStyleHash( getRootNode(), styleHash );
    _hdr.render_style_hash = styleHash;
    _hdr.stylesheet_hash = stylesheetHash;
    _hdr.render_dx = dx;
    _hdr.render_dy = dy;
    _hdr.render_docflags = _docFlags;
    _hdr.node_displaystyle_hash = _nodeDisplayStyleHashInitial; // we keep using the initial one
    CRLog::info("Updating render properties: styleHash=%x, stylesheetHash=%x, docflags=%x, width=%x, height=%x, nodeDisplayStyleHash=%x",
                _hdr.render_style_hash, _hdr.stylesheet_hash, _hdr.render_docflags, _hdr.render_dx, _hdr.render_dy, _hdr.node_displaystyle_hash);
    _doc_rendering_hash = _hdr.getRenderingHash();
    lUInt32 hints_hash = _ua_stylesheet.getHash();
    hints_hash = hints_hash * 31 + _docFlags;
    hints_hash = hints_hash * 31 + dx;
    hints_hash = hints_hash * 31 + dy;
    hints_hash = hints_hash * 31 + (_def_font.isNull() ? 0 : _def_font->getSize());
    hints_hash = hints_hash * 31 + gRenderDPI;
    hints_hash = hints_hash * 31 + getRenderBlockRenderingFlags();
    if ( hints_hash != _cr_hints_hash ) {
        // Until the next full rendering, even if going back to these settings: some DocFragments
        // may have been restyled since.
        _cr_hints_valid = false;
        _cr_hints_hash = hints_hash;
    }
}

/// check document formatting parameters before render - whether we need to reformat; returns false if render is necessary
bool ldomDocument::checkRenderContext()
{
    bool res = true;
    ldomNode * node = getRootNode();
    if (node != NULL && node->getFont().isNull()) {
        // This may happen when epubfmt.cpp has called forceReinitStyles()
        // because the EPUB contains embedded fonts: a full nodes styles
        // re-init is needed to use the new fonts (only available at end
        // of loading)
        CRLog::info("checkRenderContext: style is not set for root node");
        res = false;
    }
    int dx = _page_width;
    int dy = _page_height;
    // printf("checkRenderContext: _nodeStyleHash before %x\n", _nodeStyleHash);
    lUInt32 styleHash = calcStyleHash(_rendered, _partial_rerendering_fake_node_style_hash);
    lUInt32 stylesheetHash = (((_ua_stylesheet.getHash() * 31) + calcHash(_def_style))*31 + calcHash(_def_font))*31 + getFontFamilyFontsHash();
    //calcStyleHash( getRootNode(), styleHash );
    // printf("checkRenderContext: _nodeStyleHash after  %x\n", _nodeStyleHash);
    // printf("checkRenderContext: Style hash %x!=%x\n", styleHash, _hdr.render_style_hash);
    // printf("checkRenderContext: doc rend hash %x!=%x\n", _doc_rendering_hash, _hdr.getRenderingHash());
    // printf("checkRenderContext: Width %d!=%d\n", dx, (int)_hdr.render_dx);
    if ( styleHash != _hdr.render_style_hash ) {
        CRLog::info("checkRenderContext: Style hash doesn't match %x!=%x", styleHash, _hdr.render_style_hash);
        res = false;
        if (_just_rendered_from_cache)
            printf("CRE WARNING: cached rendering is invalid (style hash mismatch): doing full rendering\n");
    } else if ( stylesheetHash != _hdr.stylesheet_hash ) {
        CRLog::info("checkRenderContext: Stylesheet hash doesn't match %x!=%x", stylesheetHash, _hdr.stylesheet_hash);
        res = false;
        if (_just_rendered_from_cache)
            printf("CRE WARNING: cached rendering is invalid (stylesheet hash mismatch): doing full rendering\n");
    } else if ( _docFlags != _hdr.render_docflags ) {
        CRLog::info("checkRenderContext: Doc flags don't match %x!=%x", _docFlags, _hdr.render_docflags);
        res = false;
        if (_just_rendered_from_cache)
            printf("CRE WARNING: cached rendering is invalid (doc flags mismatch): doing full rendering\n");
    } else if ( dx != (int)_hdr.render_dx ) {
        CRLog::info("checkRenderContext: Width doesn't match %x!=%x", dx, (int)_hdr.render_dx);
        res = false;
        if (_just_rendered_from_cache)
            printf("CRE WARNING: cached rendering is invalid (page width mismatch): doing full rendering\n");
    } else if ( dy != (int)_hdr.render_dy ) {
        CRLog::info("checkRenderContext: Page height doesn't match %x!=%x", dy, (int)_hdr.render_dy);
        res = false;
        if (_just_rendered_from_cache)
            printf("CRE WARNING: cached rendering is invalid (page height mismatch): doing full rendering\n");
    }
    // no need to check for _nodeDisplayStyleHash != _hdr.node_displaystyle_hash:
    // this is implicitely done by styleHash != _hdr.render_style_hash (whose _nodeDisplayStyleHash is a subset)
    _just_rendered_from_cache = false;
    if ( res ) {

        //if ( pages->length()==0 ) {
//            _pagesData.reset();
//            pages->deserialize( _pagesData );
        //}

        return true;
    }
//    _hdr.render_style_hash = styleHash;
//    _hdr.stylesheet_hash = stylesheetHash;
//    _hdr.render_dx = dx;
//    _hdr.render_dy = dy;
//    _hdr.render_docflags = _docFlags;
//    CRLog::info("New render properties: styleHash=%x, stylesheetHash=%x, docflags=%x, width=%x, height=%x",
//                _hdr.render_style_hash, _hdr.stylesheet_hash, _hdr.render_docflags, _hdr.render_dx, _hdr.render_dy);
    return false;
}

#endif

void lxmlDocBase::setStyleSheet( const char * css, bool replace )
{
    lUInt32 oldHash = _ua_stylesheet.getHash();
    if ( replace ) {
        //CRLog::debug("cleaning stylesheet contents");
        _ua_stylesheet.clear();
    }
    if ( css && *css ) {
        //CRLog::debug("appending stylesheet contents: \n%s", css);
        _ua_stylesheet.parse( css, true );
        // We provide useragent_sheet=true: we are the only code
        // that sets the main CSS (including style tweaks).
        // This will allow any !important to not be overridden
        // by !important from authors stylesheets.
    }
    lUInt32 newHash = _ua_stylesheet.getHash();
    if (oldHash != newHash) {
        CRLog::debug("New stylesheet hash: %08x", newHash);
    }
}






//=====================================================
// ldomElement declaration placed here to hide DOM implementation
// use ldomNode rich interface instead
class tinyElement
{
    friend struct ldomNode;
private:
    ldomDocument * _document;
    ldomNode * _parentNode;
    lUInt16 _id;
    lUInt16 _nsid;
    LVArray < lInt32 > _children;
    ldomAttributeCollection _attrs;
    lvdom_element_render_method _rendMethod;
public:
    tinyElement( ldomDocument * document, ldomNode * parentNode, lUInt16 nsid, lUInt16 id )
    : _document(document), _parentNode(parentNode), _id(id), _nsid(nsid), _rendMethod(erm_invisible)
    { _document->_tinyElementCount++; }
    /// destructor
    ~tinyElement() { _document->_tinyElementCount--; }
};


#define NPELEM _data._elem_ptr
#define NPTEXT _data._text_ptr._str

//=====================================================

/// minimize memory consumption
void tinyNodeCollection::compact()
{
    _textStorage.compact(0xFFFFFF);
    _elemStorage.compact(0xFFFFFF);
    _rectStorage.compact(0xFFFFFF);
    _styleStorage.compact(0xFFFFFF);
}

/// allocate new tinyElement
ldomNode * tinyNodeCollection::allocTinyElement( ldomNode * parent, lUInt16 nsid, lUInt16 id )
{
    ldomNode * node = allocTinyNode( ldomNode::NT_ELEMENT );
    tinyElement * elem = new tinyElement( (ldomDocument*)this, parent, nsid, id );
    node->NPELEM = elem;
    return node;
}

static void readOnlyError()
{
    crFatalError( 125, "Text node is persistent (read-only)! Call modify() to get r/w instance." );
}

//=====================================================

// shortcut for dynamic element accessor
#ifdef _DEBUG
  #define ASSERT_NODE_NOT_NULL \
    if ( isNull() ) \
		crFatalError( 1313, "Access to null node" )
#else
  #define ASSERT_NODE_NOT_NULL
#endif

/// returns node level, 0 is root node
lUInt8 ldomNode::getNodeLevel() const
{
    const ldomNode * node = this;
    int level = 0;
    for ( ; node; node = node->getParentNode() )
        level++;
    return (lUInt8)level;
}

void ldomNode::onCollectionDestroy()
{
    if ( isNull() )
        return;
    //CRLog::trace("ldomNode::onCollectionDestroy(%d) type=%d", this->_handle._dataIndex, TNTYPE);
    switch ( TNTYPE ) {
    case NT_TEXT:
        delete _data._text_ptr;
        _data._text_ptr = NULL;
        break;
    case NT_ELEMENT:
        // ???
#if BUILD_LITE!=1
        getDocument()->clearNodeStyle( _handle._dataIndex );
#endif
        delete NPELEM;
        NPELEM = NULL;
        break;
#if BUILD_LITE!=1
    case NT_PTEXT:      // immutable (persistent) text node
        // do nothing
        break;
    case NT_PELEMENT:   // immutable (persistent) element node
        // do nothing
        break;
#endif
    }
}

void ldomNode::destroy()
{
    if ( isNull() )
        return;
    //CRLog::trace("ldomNode::destroy(%d) type=%d", this->_handle._dataIndex, TNTYPE);
    switch ( TNTYPE ) {
    case NT_TEXT:
        delete _data._text_ptr;
        break;
    case NT_ELEMENT:
        {
#if BUILD_LITE!=1
            getDocument()->clearNodeStyle(_handle._dataIndex);
#endif
            tinyElement * me = NPELEM;
            // delete children
            for ( int i=0; i<me->_children.length(); i++ ) {
                ldomNode * child = getDocument()->getTinyNode(me->_children[i]);
                if ( child )
                    child->destroy();
            }
        }
        delete NPELEM;
        NPELEM = NULL;
        break;
#if BUILD_LITE!=1
    case NT_PTEXT:
        // disable removing from storage: to minimize modifications
        //_document->_textStorage.freeNode( _data._ptext_addr._addr );
        break;
    case NT_PELEMENT:   // immutable (persistent) element node
        {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            for ( int i=0; i<me->childCount; i++ )
                getDocument()->getTinyNode( me->children[i] )->destroy();
            getDocument()->clearNodeStyle( _handle._dataIndex );
//            getDocument()->_styles.release( _data._pelem._styleIndex );
//            getDocument()->_fonts.release( _data._pelem._fontIndex );
//            _data._pelem._styleIndex = 0;
//            _data._pelem._fontIndex = 0;
            getDocument()->_elemStorage.freeNode( _data._pelem_addr );
        }
        break;
#endif
    }
    getDocument()->recycleTinyNode( _handle._dataIndex );
}

/// returns index of child node by dataIndex
int ldomNode::getChildIndex( lUInt32 dataIndex ) const
{
    // was here and twice below: dataIndex &= 0xFFFFFFF0;
    // The lowest bits of a dataIndex carry properties about the node:
    //   bit 0: 0 = text node / 1 = element node
    //   bit 1: 0 = mutable node / 1 = immutable (persistent, cached)
    // (So, all Text nodes have an even dataIndex, and Element nodes
    // all have a odd dataIndex.)
    // This '& 0xFFFFFFF0' was to clear these properties so a same
    // node can be found if these properties change (mostly useful
    // with mutable<>persistent).
    // But text nodes and Element nodes use different independant counters
    // (see tinyNodeCollection::allocTinyNode(): _elemCount++, _textCount++)
    // and we may have a text node with dataIndex 8528, and an element
    // node with dataIndex 8529, that would be confused with each other
    // if we use 0xFFFFFFF0.
    // This could cause finding the wrong node, and strange side effects.
    // With '& 0xFFFFFFF1' keep the lowest bit.
    dataIndex &= 0xFFFFFFF1;
    ASSERT_NODE_NOT_NULL;
    int parentIndex = -1;
    switch ( TNTYPE ) {
    case NT_ELEMENT:
        {
            tinyElement * me = NPELEM;
            for ( int i=0; i<me->_children.length(); i++ ) {
                if ( (me->_children[i] & 0xFFFFFFF1) == dataIndex ) {
                    // found
                    parentIndex = i;
                    break;
                }
            }
        }
        break;
#if BUILD_LITE!=1
    case NT_PELEMENT:
        {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            for ( int i=0; i<me->childCount; i++ ) {
                if ( (me->children[i] & 0xFFFFFFF1) == dataIndex ) {
                    // found
                    parentIndex = i;
                    break;
                }
            }
        }
        break;
    case NT_PTEXT:      // immutable (persistent) text node
#endif
    case NT_TEXT:
        break;
    }
    return parentIndex;
}

/// returns index of node inside parent's child collection
int ldomNode::getNodeIndex() const
{
    ASSERT_NODE_NOT_NULL;
    ldomNode * parent = getParentNode();
    if ( parent )
        return parent->getChildIndex( getDataIndex() );
    return 0;
}

/// returns true if node is document's root
bool ldomNode::isRoot() const
{
    ASSERT_NODE_NOT_NULL;
    switch ( TNTYPE ) {
    case NT_ELEMENT:
        return !NPELEM->_parentNode;
#if BUILD_LITE!=1
    case NT_PELEMENT:   // immutable (persistent) element node
        {
             ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
             return me->parentIndex==0;
        }
        break;
    case NT_PTEXT:      // immutable (persistent) text node
        {
            return getDocument()->_textStorage.getParent( _data._ptext_addr )==0;
        }
#endif
    case NT_TEXT:
        return _data._text_ptr->getParentIndex()==0;
    }
    return false;
}

/// call to invalidate cache if persistent node content is modified
void ldomNode::modified()
{
#if BUILD_LITE!=1
    if ( isPersistent() ) {
        if ( isElement() )
            getDocument()->_elemStorage.modified( _data._pelem_addr );
        else
            getDocument()->_textStorage.modified( _data._ptext_addr );
    }
#endif
}

/// changes parent of item
void ldomNode::setParentNode( ldomNode * parent )
{
    ASSERT_NODE_NOT_NULL;
#ifdef TRACE_AUTOBOX
    if ( getParentNode()!=NULL && parent != NULL )
        CRLog::trace("Changing parent of %d from %d to %d", getDataIndex(), getParentNode()->getDataIndex(), parent->getDataIndex());
#endif
    switch ( TNTYPE ) {
    case NT_ELEMENT:
        NPELEM->_parentNode = parent;
        break;
#if BUILD_LITE!=1
    case NT_PELEMENT:   // immutable (persistent) element node
        {
            lUInt32 parentIndex = parent->_handle._dataIndex;
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            if ( me->parentIndex != (int)parentIndex ) {
                me->parentIndex = parentIndex;
                modified();
            }
        }
        break;
    case NT_PTEXT:      // immutable (persistent) text node
        {
            lUInt32 parentIndex = parent->_handle._dataIndex;
            getDocument()->_textStorage.setParent(_data._ptext_addr, parentIndex);
            //_data._ptext_addr._parentIndex = parentIndex;
            //_document->_textStorage.setTextParent( _data._ptext_addr._addr, parentIndex );
        }
        break;
#endif
    case NT_TEXT:
        {
            lUInt32 parentIndex = parent->_handle._dataIndex;
            _data._text_ptr->setParentIndex( parentIndex );
        }
        break;
    }
}

/// returns dataIndex of node's parent, 0 if no parent
int ldomNode::getParentIndex() const
{
    ASSERT_NODE_NOT_NULL;

    switch ( TNTYPE ) {
    case NT_ELEMENT:
        return NPELEM->_parentNode ? NPELEM->_parentNode->getDataIndex() : 0;
#if BUILD_LITE!=1
    case NT_PELEMENT:   // immutable (persistent) element node
        {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            return me->parentIndex;
        }
        break;
    case NT_PTEXT:      // immutable (persistent) text node
        return getDocument()->_textStorage.getParent(_data._ptext_addr);
#endif
    case NT_TEXT:
        return _data._text_ptr->getParentIndex();
    }
    return 0;
}

/// returns pointer to parent node, NULL if node has no parent
ldomNode * ldomNode::getParentNode() const
{
    ASSERT_NODE_NOT_NULL;
    int parentIndex = 0;
    switch ( TNTYPE ) {
    case NT_ELEMENT:
        return NPELEM->_parentNode;
#if BUILD_LITE!=1
    case NT_PELEMENT:   // immutable (persistent) element node
        {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            parentIndex = me->parentIndex;
        }
        break;
    case NT_PTEXT:      // immutable (persistent) text node
        parentIndex = getDocument()->_textStorage.getParent(_data._ptext_addr);
        break;
#endif
    case NT_TEXT:
        parentIndex = _data._text_ptr->getParentIndex();
        break;
    }
    return parentIndex ? getTinyNode(parentIndex) : NULL;
}

/// returns true child node is element
bool ldomNode::isChildNodeElement( lUInt32 index ) const
{
    ASSERT_NODE_NOT_NULL;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        int n = me->_children[index];
        return ( (n & 1)==1 );
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        int n = me->children[index];
        return ( (n & 1)==1 );
    }
#endif
}

/// returns true child node is text
bool ldomNode::isChildNodeText( lUInt32 index ) const
{
    ASSERT_NODE_NOT_NULL;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        int n = me->_children[index];
        return ( (n & 1)==0 );
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        int n = me->children[index];
        return ( (n & 1)==0 );
    }
#endif
}

/// returns child node by index, NULL if node with this index is not element or nodeTag!=0 and element node name!=nodeTag
ldomNode * ldomNode::getChildElementNode( lUInt32 index, const lChar32 * nodeTag ) const
{
    lUInt16 nodeId = getDocument()->getElementNameIndex(nodeTag);
    return getChildElementNode( index, nodeId );
}

/// returns child node by index, NULL if node with this index is not element or nodeId!=0 and element node id!=nodeId
ldomNode * ldomNode::getChildElementNode( lUInt32 index, lUInt16 nodeId ) const
{
    ASSERT_NODE_NOT_NULL;
    ldomNode * res = NULL;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        int n = me->_children[index];
        if ( (n & 1)==0 ) // not element
            return NULL;
        res = getTinyNode( n );
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        int n = me->children[index];
        if ( (n & 1)==0 ) // not element
            return NULL;
        res = getTinyNode( n );
    }
#endif
    if ( res && nodeId!=0 && res->getNodeId()!=nodeId )
        res = NULL;
    return res;
}

/// returns child node by index
ldomNode * ldomNode::getChildNode( lUInt32 index ) const
{
    ASSERT_NODE_NOT_NULL;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        return getTinyNode( me->_children[index] );
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return getTinyNode( me->children[index] );
    }
#endif
}

/// returns element child count
int ldomNode::getChildCount() const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return 0;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        return me->_children.length();
#if BUILD_LITE!=1
    } else {
        // persistent element
        // persistent element
        {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
//            if ( me==NULL ) { // DEBUG
//                me = _document->_elemStorage.getElem( _data._pelem_addr );
//            }
            return me->childCount;
        }
    }
#endif
}

/// returns element attribute count
int ldomNode::getAttrCount() const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return 0;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        return me->_attrs.length();
#if BUILD_LITE!=1
    } else {
        // persistent element
        {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            return me->attrCount;
        }
    }
#endif
}

/// returns attribute value by attribute name id and namespace id
const lString32 & ldomNode::getAttributeValue( lUInt16 nsid, lUInt16 id ) const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return lString32::empty_str;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        lUInt32 valueId = me->_attrs.get( nsid, id );
        if ( valueId==LXML_ATTR_VALUE_NONE )
            return lString32::empty_str;
        return getDocument()->getAttrValue(valueId);
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        lUInt32 valueId = me->getAttrValueId( nsid, id );
        if ( valueId==LXML_ATTR_VALUE_NONE )
            return lString32::empty_str;
        return getDocument()->getAttrValue(valueId);
    }
#endif
}

/// returns attribute value by attribute name and namespace
const lString32 & ldomNode::getAttributeValue( const lChar32 * nsName, const lChar32 * attrName ) const
{
    ASSERT_NODE_NOT_NULL;
    lUInt16 nsId = (nsName && nsName[0]) ? getDocument()->getNsNameIndex( nsName ) : LXML_NS_ANY;
    lUInt16 attrId = getDocument()->getAttrNameIndex( attrName );
    return getAttributeValue( nsId, attrId );
}

/// returns attribute value by attribute name and namespace
const lString32 & ldomNode::getAttributeValue( const lChar8 * nsName, const lChar8 * attrName ) const
{
    ASSERT_NODE_NOT_NULL;
    lUInt16 nsId = (nsName && nsName[0]) ? getDocument()->getNsNameIndex( nsName ) : LXML_NS_ANY;
    lUInt16 attrId = getDocument()->getAttrNameIndex( attrName );
    return getAttributeValue( nsId, attrId );
}

/// returns attribute by index
const lxmlAttribute * ldomNode::getAttribute( lUInt32 index ) const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return NULL;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        return me->_attrs[index];
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return me->attr( index );
    }
#endif
}

/// returns true if element node has attribute with specified name id and namespace id
bool ldomNode::hasAttribute( lUInt16 nsid, lUInt16 id ) const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return false;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        tinyElement * me = NPELEM;
        lUInt32 valueId = me->_attrs.get( nsid, id );
        return ( valueId!=LXML_ATTR_VALUE_NONE );
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return (me->findAttr( nsid, id ) != NULL);
    }
#endif
}

/// returns attribute name by index
const lString32 & ldomNode::getAttributeName( lUInt32 index ) const
{
    ASSERT_NODE_NOT_NULL;
    const lxmlAttribute * attr = getAttribute( index );
    if ( attr )
        return getDocument()->getAttrName( attr->id );
    return lString32::empty_str;
}

/// sets attribute value
void ldomNode::setAttributeValue( lUInt16 nsid, lUInt16 id, const lChar32 * value )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    lUInt32 valueIndex = getDocument()->getAttrValueIndex(value);
#if BUILD_LITE!=1
    if ( isPersistent() ) {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        lxmlAttribute * attr = me->findAttr( nsid, id );
        if ( attr ) {
            attr->index = valueIndex;
            modified();
            return;
        }
        // else: convert to modifable and continue as non-persistent
        modify();
    }
#endif
    // element
    tinyElement * me = NPELEM;
    me->_attrs.set(nsid, id, valueIndex);
    if (nsid == LXML_NS_NONE)
        getDocument()->onAttributeSet( id, valueIndex, this );
}

/// returns attribute value by attribute name id, looking at children if needed
const lString32 & ldomNode::getFirstInnerAttributeValue( lUInt16 nsid, lUInt16 id ) const
{
    ASSERT_NODE_NOT_NULL;
    if (hasAttribute(nsid, id))
        return getAttributeValue(nsid, id);
    ldomNode * n = (ldomNode *) this;
    if (n->isElement() && n->getChildCount() > 0) {
        int nextChildIndex = 0;
        n = n->getChildNode(nextChildIndex);
        while (true) {
            // Check only the first time we met a node (nextChildIndex == 0)
            // and not when we get back to it from a child to process next sibling
            if (nextChildIndex == 0) {
                if (n->isElement() && n->hasAttribute(nsid, id))
                    return n->getAttributeValue(nsid, id);
            }
            // Process next child
            if (n->isElement() && nextChildIndex < n->getChildCount()) {
                n = n->getChildNode(nextChildIndex);
                nextChildIndex = 0;
                continue;
            }
            // No more child, get back to parent and have it process our sibling
            nextChildIndex = n->getNodeIndex() + 1;
            n = n->getParentNode();
            if (!n) // back to root node
                break;
            if (n == this && nextChildIndex >= n->getChildCount())
                // back to this node, and done with its children
                break;
        }
    }
    return lString32::empty_str;
}

/// returns all attribute values by attribute name id, looking at all children
void ldomNode::getAllInnerAttributeValues( lUInt16 nsid, lUInt16 id, lString32Collection & values ) const
{
    ASSERT_NODE_NOT_NULL;
    values.clear();
    if (hasAttribute(nsid, id))
        values.add( getAttributeValue(nsid, id) );
    ldomNode * n = (ldomNode *) this;
    if (n->isElement() && n->getChildCount() > 0) {
        int nextChildIndex = 0;
        n = n->getChildNode(nextChildIndex);
        while (true) {
            // Check only the first time we met a node (nextChildIndex == 0)
            // and not when we get back to it from a child to process next sibling
            if (nextChildIndex == 0) {
                if (n->isElement() && n->hasAttribute(nsid, id)) {
                    lString32 v = n->getAttributeValue(nsid, id);
                    if (!values.contains(v))
                        values.add(v);
                }
            }
            // Process next child
            if (n->isElement() && nextChildIndex < n->getChildCount()) {
                n = n->getChildNode(nextChildIndex);
                nextChildIndex = 0;
                continue;
            }
            // No more child, get back to parent and have it process our sibling
            nextChildIndex = n->getNodeIndex() + 1;
            n = n->getParentNode();
            if (!n) // back to root node
                break;
            if (n == this && nextChildIndex >= n->getChildCount())
                // back to this node, and done with its children
                break;
        }
    }
}

/// returns element type structure pointer if it was set in document for this element name
const css_elem_def_props_t * ldomNode::getElementTypePtr()
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return NULL;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        const css_elem_def_props_t * res = getDocument()->getElementTypePtr(NPELEM->_id);
//        if ( res && res->is_object ) {
//            CRLog::trace("Object found");
//        }
        return res;
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        const css_elem_def_props_t * res = getDocument()->getElementTypePtr(me->id);
//        if ( res && res->is_object ) {
//            CRLog::trace("Object found");
//        }
        return res;
    }
#endif
}

/// returns element name id
lUInt16 ldomNode::getNodeId() const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return 0;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
        // element
#endif
        return NPELEM->_id;
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return me->id;
    }
#endif
}

/// returns element namespace id
lUInt16 ldomNode::getNodeNsId() const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return 0;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
        // element
#endif
        return NPELEM->_nsid;
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return me->nsid;
    }
#endif
}

/// replace element name id with another value
void ldomNode::setNodeId( lUInt16 id )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
        // element
#endif
        NPELEM->_id = id;
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        me->id = id;
        modified();
    }
#endif
}

/// returns element name
const lString32 & ldomNode::getNodeName() const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return lString32::empty_str;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
        // element
#endif
        return getDocument()->getElementName(NPELEM->_id);
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return getDocument()->getElementName(me->id);
    }
#endif
}

/// returns element name
bool ldomNode::isNodeName(const char * s) const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return false;
    lUInt16 index = getDocument()->findElementNameIndex(s);
    if (!index)
        return false;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
        // element
#endif
        return index == NPELEM->_id;
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return index == me->id;
    }
#endif
}

/// returns element namespace name
const lString32 & ldomNode::getNodeNsName() const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return lString32::empty_str;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
#endif
        // element
        return getDocument()->getNsName(NPELEM->_nsid);
#if BUILD_LITE!=1
    } else {
        // persistent element
        ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
        return getDocument()->getNsName(me->nsid);
    }
#endif
}



/// returns text node text as wide string
lString32 ldomNode::getText( lChar32 blockDelimiter, int maxSize ) const
{
    ASSERT_NODE_NOT_NULL;
    switch ( TNTYPE ) {
#if BUILD_LITE!=1
    case NT_PELEMENT:
#endif
    case NT_ELEMENT:
        {
            lString32 txt;
            unsigned cc = getChildCount();
            for ( unsigned i=0; i<cc; i++ ) {
                ldomNode * child = getChildNode(i);
                txt += child->getText(blockDelimiter, maxSize);
                if (maxSize != 0 && txt.length() > maxSize)
                    break;
                if (i >= cc - 1)
                    break;
#if BUILD_LITE!=1
                if ( blockDelimiter && child->isElement() ) {
                    if ( !child->getStyle().isNull() && child->getStyle()->display == css_d_block )
                        txt << blockDelimiter;
                }
#endif
            }
            return txt;
        }
        break;
#if BUILD_LITE!=1
    case NT_PTEXT:
        return Utf8ToUnicode(getDocument()->_textStorage.getText( _data._ptext_addr ));
#endif
    case NT_TEXT:
        return _data._text_ptr->getText32();
    }
    return lString32::empty_str;
}

/// returns text node text as utf8 string
lString8 ldomNode::getText8( lChar8 blockDelimiter, int maxSize ) const
{
    ASSERT_NODE_NOT_NULL;
    switch ( TNTYPE ) {
    case NT_ELEMENT:
#if BUILD_LITE!=1
    case NT_PELEMENT:
        {
            lString8 txt;
            int cc = getChildCount();
            for (int i = 0; i < cc; i++) {
                ldomNode * child = getChildNode(i);
                txt += child->getText8(blockDelimiter, maxSize);
                if (maxSize != 0 && txt.length() > maxSize)
                    break;
                if (i >= getChildCount() - 1)
                    break;
                if ( blockDelimiter && child->isElement() ) {
                    if ( !child->getStyle().isNull() && child->getStyle()->display == css_d_block )
                        txt << blockDelimiter;
                }
            }
            return txt;
        }
        break;
    case NT_PTEXT:
        return getDocument()->_textStorage.getText( _data._ptext_addr );
#endif
    case NT_TEXT:
        return _data._text_ptr->getText();
    }
    return lString8::empty_str;
}

/// sets text node text as wide string
void ldomNode::setText( lString32 str )
{
    ASSERT_NODE_NOT_NULL;
    switch ( TNTYPE ) {
    case NT_ELEMENT:
        readOnlyError();
        break;
#if BUILD_LITE!=1
    case NT_PELEMENT:
        readOnlyError();
        break;
    case NT_PTEXT:
        {
            // convert persistent text to mutable
            lUInt32 parentIndex = getDocument()->_textStorage.getParent(_data._ptext_addr);
            getDocument()->_textStorage.freeNode( _data._ptext_addr );
            _data._text_ptr = new ldomTextNode( parentIndex, UnicodeToUtf8(str) );
            // change type from PTEXT to TEXT
            _handle._dataIndex = (_handle._dataIndex & ~0xF) | NT_TEXT;
        }
        break;
#endif
    case NT_TEXT:
        {
            _data._text_ptr->setText( str );
        }
        break;
    }
}

/// sets text node text as utf8 string
void ldomNode::setText8( lString8 utf8 )
{
    ASSERT_NODE_NOT_NULL;
    switch ( TNTYPE ) {
    case NT_ELEMENT:
        readOnlyError();
        break;
#if BUILD_LITE!=1
    case NT_PELEMENT:
        readOnlyError();
        break;
    case NT_PTEXT:
        {
            // convert persistent text to mutable
            lUInt32 parentIndex = getDocument()->_textStorage.getParent(_data._ptext_addr);
            getDocument()->_textStorage.freeNode( _data._ptext_addr );
            _data._text_ptr = new ldomTextNode( parentIndex, utf8 );
            // change type from PTEXT to TEXT
            _handle._dataIndex = (_handle._dataIndex & ~0xF) | NT_TEXT;
        }
        break;
#endif
    case NT_TEXT:
        {
            _data._text_ptr->setText( utf8 );
        }
        break;
    }
}

#if BUILD_LITE!=1
/// returns node absolute rectangle
void ldomNode::getAbsRect( lvRect & rect, bool inner )
{
    ASSERT_NODE_NOT_NULL;
    ldomNode * node = this;
    RenderRectAccessor fmt( node );
    rect.left = fmt.getX();
    rect.top = fmt.getY();
    rect.right = fmt.getWidth();
    rect.bottom = fmt.getHeight();
    if ( inner && RENDER_RECT_HAS_FLAG(fmt, INNER_FIELDS_SET) ) {
        // This flag is set only when in enhanced rendering mode, and
        // only on erm_final nodes.
        rect.left += fmt.getInnerX();     // add padding left
        rect.top += fmt.getInnerY();      // add padding top
        rect.right = fmt.getInnerWidth(); // replace by inner width
    }
    node = node->getParentNode();
    for (; node; node = node->getParentNode())
    {
        RenderRectAccessor fmt( node );
        rect.left += fmt.getX();
        rect.top += fmt.getY();
        if ( RENDER_RECT_HAS_FLAG(fmt, INNER_FIELDS_SET) ) {
            // getAbsRect() is mostly used on erm_final nodes. So,
            // if we meet another erm_final node in our parent, we are
            // probably an embedded floatBox or inlineBox. Embedded
            // floatBoxes or inlineBoxes are positioned according
            // to the inner LFormattedText, so we need to account
            // for these padding shifts.
            rect.left += fmt.getInnerX();     // add padding left
            rect.top += fmt.getInnerY();      // add padding top
        }
    }
    rect.bottom += rect.top;
    rect.right += rect.left;
}

/// returns render data structure
void ldomNode::getRenderData( lvdomElementFormatRec & dst)
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() ) {
        dst.clear();
        return;
    }
    getDocument()->_rectStorage.getRendRectData(_handle._dataIndex, &dst);
}

/// sets new value for render data structure
void ldomNode::setRenderData( lvdomElementFormatRec & newData)
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    getDocument()->_rectStorage.setRendRectData(_handle._dataIndex, &newData);
}

/// sets node rendering structure pointer
void ldomNode::clearRenderData()
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    lvdomElementFormatRec rec;
    getDocument()->_rectStorage.setRendRectData(_handle._dataIndex, &rec);
}
/// reset node rendering structure pointer for sub-tree
void ldomNode::clearRenderDataRecursive()
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    lvdomElementFormatRec rec;
    getDocument()->_rectStorage.setRendRectData(_handle._dataIndex, &rec);
    int cnt = getChildCount();
    for (int i=0; i<cnt; i++) {
        ldomNode * child = getChildNode( i );
        if ( child->isElement() ) {
            child->clearRenderDataRecursive();
        }
    }
}
#endif

/// calls specified function recursively for all elements of DOM tree, children before parent
void ldomNode::recurseElementsDeepFirst( void (*pFun)( ldomNode * node ) )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    int cnt = getChildCount();
    for (int i=0; i<cnt; i++)
    {
        ldomNode * child = getChildNode( i );
        if ( child && child->isElement() )
        {
            child->recurseElementsDeepFirst( pFun );
        }
    }
    pFun( this );
}

#if BUILD_LITE!=1
static void updateRendMethodRecursive( ldomNode * node, LVHashTable<lUInt32, bool> * skip )
{
    if ( !node->isElement() )
        return;
    int cnt = node->getChildCount();
    for ( int i=0; i < cnt; i++ ) {
        ldomNode * child = node->getChildNode( i );
        if ( child && child->isElement() && (!skip || !skip->get( child->getDataIndex() )) )
            updateRendMethodRecursive( child, skip );
    }
    node->initNodeRendMethod();
    // Also clean up node previous positionings (they were set while in
    // a previous page drawing phase), that could otherwise have negative
    // impact on the coming rendering (noticeable with table elements).
    RenderRectAccessor fmt( node );
    fmt.clear();
    fmt.push();
}

/// init render method for the whole subtree (skipping elements in 'skip' and their descendants)
void ldomNode::initNodeRendMethodRecursive( LVHashTable<lUInt32, bool> * skip )
{
    ASSERT_NODE_NOT_NULL;
    updateRendMethodRecursive( this, skip );
}
#endif

#if 0
static void updateStyleData( ldomNode * node )
{
    if ( node->getNodeId()==el_DocFragment )
        node->applyNodeStylesheet();
    node->initNodeStyle();
}
#endif

#if BUILD_LITE!=1
// docFragmentIdx: the DocFragment sibling index `node` is nested under, tracked
// down through the recursion as we go (rather than have initNodeFont() walk
// back up the ancestor chain to re-discover it for every single node).
static void updateStyleDataRecursive( ldomNode * node, LVDocViewCallback * progressCallback, int & lastProgressPercent, int docFragmentIdx )
{
    if ( !node->isElement() )
        return;
    bool styleSheetChanged = false;

    // DocFragment (for epub) and body (for html) may hold some stylesheet
    // as first child or a link to stylesheet file in attribute
    if ( node->getNodeId()==el_DocFragment || node->getNodeId()==el_body ) {
        if ( node->getNodeId()==el_DocFragment )
            docFragmentIdx = (int)node->getNodeIndex();
        styleSheetChanged = node->applyNodeStylesheet();
        if ( styleSheetChanged ) {
            // For HTML files, if the parent of this <body> is a <html>,
            // re-init its styles so this stylesheet can apply to it.
            // (For EPUBs, the DocFragment, which has replaced the <html>
            // element, will be initNodeStyle()'ed just below.)
            ldomNode * parentNode = node->getParentNode();
            if ( parentNode->getNodeId() == el_html ) {
                parentNode->initNodeStyle(docFragmentIdx);
            }
        }
        // We don't have access to much metric to show the progress of
        // this recursive phase. Do that anyway as we progress among
        // the collection of DocFragments.
        if ( progressCallback && node->getNodeId()==el_DocFragment ) {
            int nbDocFragments = node->getParentNode()->getChildCount();
            if (nbDocFragments == 0) // should not happen (but avoid clang-tidy warning)
                nbDocFragments = 1;
            int percent = 100 * node->getNodeIndex() / nbDocFragments;
            if ( percent != lastProgressPercent ) {
                progressCallback->OnNodeStylesUpdateProgress( percent );
                lastProgressPercent = percent;
            }
        }
    }

    node->initNodeStyle(docFragmentIdx);
    int n = node->getChildCount();
    for ( int i=0; i<n; i++ ) {
        ldomNode * child = node->getChildNode(i);
        if ( child->isElement() )
            updateStyleDataRecursive( child, progressCallback, lastProgressPercent, docFragmentIdx );
    }
    if ( styleSheetChanged )
        node->getDocument()->getStyleSheet()->pop();
}

/// init render method for the whole subtree
void ldomNode::initNodeStyleRecursive( LVDocViewCallback * progressCallback )
{
    if (progressCallback)
        progressCallback->OnNodeStylesUpdateStart();
    getDocument()->_fontMap.clear();
    int lastProgressPercent = -1;
    updateStyleDataRecursive( this, progressCallback, lastProgressPercent, -1 );
    //recurseElements( updateStyleData );
    if (progressCallback)
        progressCallback->OnNodeStylesUpdateEnd();
}
#endif

/// calls specified function recursively for all elements of DOM tree
void ldomNode::recurseElements( void (*pFun)( ldomNode * node ) )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    pFun( this );
    int cnt = getChildCount();
    for (int i=0; i<cnt; i++)
    {
        ldomNode * child = getChildNode( i );
        if ( child->isElement() )
        {
            child->recurseElements( pFun );
        }
    }
}

/// calls specified function recursively for all elements of DOM tree
void ldomNode::recurseMatchingElements( void (*pFun)( ldomNode * node ), bool (*matchFun)( ldomNode * node ) )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    if ( !matchFun( this ) ) {
        return;
    }
    pFun( this );
    int cnt = getChildCount();
    for (int i=0; i<cnt; i++)
    {
        ldomNode * child = getChildNode( i );
        if ( child->isElement() )
        {
            child->recurseMatchingElements( pFun, matchFun );
        }
    }
}

/// calls specified function recursively for all nodes of DOM tree
void ldomNode::recurseNodes( void (*pFun)( ldomNode * node ) )
{
    ASSERT_NODE_NOT_NULL;
    pFun( this );
    if ( isElement() )
    {
        int cnt = getChildCount();
        for (int i=0; i<cnt; i++)
        {
            ldomNode * child = getChildNode( i );
            child->recurseNodes( pFun );
        }
    }
}

/// returns first text child element
ldomNode * ldomNode::getFirstTextChild(bool skipEmpty)
{
    ASSERT_NODE_NOT_NULL;
    if ( isText() ) {
        if ( !skipEmpty )
            return this;
        lString32 txt = getText();
        bool nonSpaceFound = false;
        for ( int i=0; i<txt.length(); i++ ) {
            lChar32 ch = txt[i];
            if ( ch!=' ' && ch!='\t' && ch!='\r' && ch!='\n' ) {
                nonSpaceFound = true;
                break;
            }
        }
        if ( nonSpaceFound )
            return this;
        return NULL;
    }
    for ( int i=0; i<(int)getChildCount(); i++ ) {
        ldomNode * p = getChildNode(i)->getFirstTextChild(skipEmpty);
        if (p)
            return p;
    }
    return NULL;
}

/// returns last text child element
ldomNode * ldomNode::getLastTextChild()
{
    ASSERT_NODE_NOT_NULL;
    if ( isText() )
        return this;
    else {
        for ( int i=(int)getChildCount()-1; i>=0; i-- ) {
            ldomNode * p = getChildNode(i)->getLastTextChild();
            if (p)
                return p;
        }
    }
    return NULL;
}


#if BUILD_LITE!=1
/// find node by coordinates of point in formatted document
ldomNode * ldomNode::elementFromPoint( lvPoint pt, int direction, bool strict_bounds_checking )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return NULL;
    ldomNode * enode = this;
    lvdom_element_render_method rm = enode->getRendMethod();
    if ( rm == erm_invisible ) {
        return NULL;
    }

    if ( rm == erm_inline ) {
        // We shouldn't meet erm_inline here, as our purpose is to return
        // a final node (so, the container of inlines), and not look further
        // (it's ldomDocument::createXPointer(pt) job to look at this final
        // node rendered content to find the exact text node and char at pt).
        // Except in the "pt.y is inside the box bottom overflow" case below,
        // and that box is erm_final (see there for more comments).
        // We should navigate all the erm_inline nodes, looking for
        // non-erm_inline ones that may be in that overflow and containt pt.
        // erm_inline nodes don't have a RenderRectAccessor(), so their x/y
        // shifts are 0, and any inner block node had its RenderRectAccessor
        // x/y offsets positioned related to the final block. So, no need
        // to shift pt: just recursively call elementFromPoint() as-is,
        // and we'll be recursively navigating inline nodes here.
        int count = getChildCount();
        for ( int i=0; i<count; i++ ) {
            ldomNode * p = getChildNode( i );
            ldomNode * e = p->elementFromPoint( pt, direction );
            if ( e ) // found it!
                return e;
        }
        return NULL; // nothing found
    }

    RenderRectAccessor fmt( this );

    if ( BLOCK_RENDERING_N(this, ENHANCED) ) {
        // In enhanced rendering mode, because of collapsing of vertical margins
        // and the fact that we did not update style margins to their computed
        // values, a children box with margins can overlap its parent box, if
        // the child bigger margin collapsed with the parent smaller margin.
        // So, if we ignore the margins, there can be holes along the vertical
        // axis (these holes are the collapsed margins). But the content boxes
        // (without margins) don't overlap.
        if ( direction >= PT_DIR_EXACT ) { // PT_DIR_EXACT or PT_DIR_SCAN_FORWARD*
            // We get the parent node's children in ascending order
            // It could just be:
            //   if ( pt.y >= fmt.getY() + fmt.getHeight() )
            //       // Box fully before pt.y: not a candidate, next one may be
            //       return NULL;
            // but, because of possible floats overflowing their container element,
            // and we want to check if pt is inside any of them, we directly
            // check with bottom overflow included (just to avoid 2 tests
            // in the most common case when there is no overflow).
            if ( pt.y >= fmt.getY() + fmt.getHeight() + fmt.getBottomOverflow() ) {
                // Box (with overflow) fully before pt.y: not a candidate, next one may be
                return NULL;
            }
            if ( pt.y >= fmt.getY() + fmt.getHeight() ) { // pt.y is inside the box bottom overflow
                // Get back absolute coordinates of pt
                lvPoint pt0;
                ldomNode * parentNode = getParentNode();
                if ( parentNode ) {
                    lvRect rc;
                    parentNode->getAbsRect( rc );
                    pt0 = lvPoint(rc.left+pt.x, rc.top+pt.y );
                }
                else {
                    // No parent node: we are the root node (and the origin of absolute coordinates)
                    pt0 = pt;
                }
                // Check each of this element's children if pt is inside it (so, we'll
                // go by here for each of them that has some overflow too, and that
                // contributed to making this element's overflow.)
                // Note that if this node is erm_final, its bottom overflow must have
                // been set by some inner embedded float. But this final block's children
                // are erm_inline, and the float might be deep among inlines' children.
                // erm_inline nodes don't have their RenderRectAccessor set, so the
                // bottom overflow is not propagated thru them, and we would be in
                // the above case ("Box (with overflow) fully before pt.y"), not
                // looking at inlines' children. We handle this case above (at the
                // start of this function) by looking at erm_inline's children for
                // non-erm_inline nodes before checking any x/y or bottom overflow.
                int count = getChildCount();
                for ( int i=0; i<count; i++ ) {
                    ldomNode * p = getChildNode( i );
                    // Find an inner erm_final element that has pt in it: for now, it can
                    // only be a float. Use PT_DIR_EXACT to really check for x boundaries.
                    ldomNode * e = p->elementFromPoint( lvPoint(pt.x-fmt.getX(), pt.y-fmt.getY()), PT_DIR_EXACT );
                    if ( e ) {
                        // Just to be sure, as elementFromPoint() may be a bit fuzzy in its
                        // checks, double check that pt is really inside that e rect.
                        lvRect erc;
                        e->getAbsRect( erc );
                        if ( erc.isPointInside(pt0) ) {
                            return e; // return this inner erm_final
                        }
                    }
                }
                return NULL; // Nothing found in the overflow
            }
            // There is one special case to skip: floats that may have been
            // positioned after their normal y (because of clear:, or because
            // of not enough width). Their following non-float siblings (after
            // in the HTML/DOM tree) may have a lower fmt.getY().
            if ( isFloatingBox() && pt.y < fmt.getY() ) {
                // Float starts after pt.y: next non-float siblings may contain pt.y
                return NULL;
            }
            // When children of the parent node have been re-ordered, we can't
            // trust the ordering, and if pt.y is before fmt.getY(), we might
            // still find it in a next node that have been re-ordered before
            // this one for rendering.
            // Note: for now, happens only with re-ordered table rows, so
            // we're only ensuring it here for y. This check might have to
            // also be done elsewhere in this function when we use it for
            // other things.
            if ( strict_bounds_checking && pt.y < fmt.getY() ) {
                // Box fully after pt.y: not a candidate, next one
                // (if reordered) may be
                return NULL;
            }
            // pt.y is inside the box (without overflows), go on with it.
            // Note: we don't check for next elements which may have a top
            // overflow and have pt.y inside it, because it would be a bit
            // more twisted here, and it's less common that floats overflow
            // their container's top (they need to have negative margins).
        }
        else { // PT_DIR_SCAN_BACKWARD*
            // We get the parent node's children in descending order
            if ( pt.y < fmt.getY() ) {
                // Box fully after pt.y: not a candidate, next one may be
                return NULL;
            }
            if ( strict_bounds_checking && pt.y >= fmt.getY() + fmt.getHeight() ) {
                // Box fully before pt.y: not a candidate, next one
                // (if reordered) may be
                return NULL;
            }
        }
    }
    else {
        // In legacy rendering mode, all boxes (with their margins added) touch
        // each other, and the boxes of children are fully contained (with
        // their margins added) in their parent box.

        // Styles margins set on <TR>, <THEAD> and the like are ignored
        // by table layout algorithm (as per CSS specs)
        // (erm_table_row_group, erm_table_header_group, erm_table_footer_group, erm_table_row)
        bool ignore_margins = rm >= erm_table_row_group && rm <= erm_table_row;

        int top_margin = ignore_margins ? 0 : lengthToPx(enode, enode->getStyle()->margin[2], fmt.getWidth());
        if ( pt.y < fmt.getY() - top_margin) {
            if ( direction >= PT_DIR_SCAN_FORWARD && rm == erm_final )
                return this;
            return NULL;
        }
        int bottom_margin = ignore_margins ? 0 : lengthToPx(enode, enode->getStyle()->margin[3], fmt.getWidth());
        if ( pt.y >= fmt.getY() + fmt.getHeight() + bottom_margin ) {
            if ( direction <= PT_DIR_SCAN_BACKWARD && rm == erm_final )
                return this;
            return NULL;
        }
    }

    if ( direction == PT_DIR_EXACT ) {
        // (We shouldn't check for pt.x when we are given PT_DIR_SCAN_*.
        // In full text search, we might not find any and get locked
        // on some page.)
        if ( pt.x >= fmt.getX() + fmt.getWidth() ) {
            return NULL;
        }
        if ( pt.x < fmt.getX() ) {
            return NULL;
        }
        // We now do this above check in all cases.
        // Previously:
        //
        //   We also don't need to do it if pt.x=0, which is often used
        //   to get current page top or range xpointers.
        //   We are given a x>0 when tap/hold to highlight text or find
        //   a link, and checking x vs fmt.x and width allows for doing
        //   that correctly in 2nd+ table cells.
        //
        //   No need to check if ( pt.x < fmt.getX() ): we probably
        //   meet the multiple elements that can be formatted on a same
        //   line in the order they appear as children of their parent,
        //   we can simply just ignore those who end before our pt.x.
        //   But check x if we happen to be on a floating node (which,
        //   with float:right, can appear first in the DOM but be
        //   displayed at a higher x)
        //    if ( pt.x < fmt.getX() && enode->isFloatingBox() ) {
        //        return NULL;
        //    }
        // This is no more true, now that we support RTL tables and
        // we can meet cells in the reverse of their logical order.
        // We could add more conditions (like parentNode->getRendMethod()>=erm_table),
        // but let's just check this in all cases when direction=0.
    }
    if ( rm == erm_final ) {
        // Final node, that's what we looked for
        return this;
    }
    // Not a final node, but a block container node that must contain
    // the final node we look for: check its children.
    int count = getChildCount();
    strict_bounds_checking = RENDER_RECT_HAS_FLAG(fmt, CHILDREN_RENDERING_REORDERED);
    if ( direction >= PT_DIR_EXACT ) { // PT_DIR_EXACT or PT_DIR_SCAN_FORWARD*
        for ( int i=0; i<count; i++ ) {
            ldomNode * p = getChildNode( i );
            ldomNode * e = p->elementFromPoint( lvPoint(pt.x-fmt.getX(), pt.y-fmt.getY()), direction, strict_bounds_checking );
            if ( e )
                return e;
        }
    } else {
        for ( int i=count-1; i>=0; i-- ) {
            ldomNode * p = getChildNode( i );
            ldomNode * e = p->elementFromPoint( lvPoint(pt.x-fmt.getX(), pt.y-fmt.getY()), direction, strict_bounds_checking );
            if ( e )
                return e;
        }
    }
    return this;
}

/// find final node by coordinates of point in formatted document
ldomNode * ldomNode::finalBlockFromPoint( lvPoint pt )
{
    ASSERT_NODE_NOT_NULL;
    ldomNode * elem = elementFromPoint( pt, PT_DIR_EXACT );
    if ( elem && elem->getRendMethod() == erm_final )
        return elem;
    return NULL;
}
#endif

/// returns rendering method
lvdom_element_render_method ldomNode::getRendMethod()
{
    ASSERT_NODE_NOT_NULL;
    if ( isElement() ) {
#if BUILD_LITE!=1
        if ( !isPersistent() ) {
#endif
            return NPELEM->_rendMethod;
#if BUILD_LITE!=1
        } else {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            return (lvdom_element_render_method)me->rendMethod;
        }
#endif
    }
    return erm_invisible;
}

/// sets rendering method
void ldomNode::setRendMethod( lvdom_element_render_method method )
{
    ASSERT_NODE_NOT_NULL;
    if ( isElement() ) {
#if BUILD_LITE!=1
        if ( !isPersistent() ) {
#endif
            NPELEM->_rendMethod = method;
#if BUILD_LITE!=1
        } else {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            if ( me->rendMethod != method ) {
                me->rendMethod = (lUInt8)method;
                modified();
            }
        }
#endif
    }
}

#if BUILD_LITE!=1
/// returns element style record
css_style_ref_t ldomNode::getStyle() const
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return css_style_ref_t();
    css_style_ref_t res = getDocument()->getNodeStyle( _handle._dataIndex );
    return res;
}

/// returns element font
font_ref_t ldomNode::getFont()
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return font_ref_t();
    return getDocument()->getNodeFont( _handle._dataIndex );
}

/// sets element font
void ldomNode::setFont( font_ref_t font )
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        getDocument()->setNodeFont( _handle._dataIndex, font );
    }
}

/// sets element style record
void ldomNode::setStyle( css_style_ref_t & style )
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        getDocument()->setNodeStyle( _handle._dataIndex, style );
    }
}

bool ldomNode::initNodeFont(int docFragmentIdx)
{
    if ( !isElement() )
        return false;
    lUInt16 style = getDocument()->getNodeStyleIndex( _handle._dataIndex );
    lUInt16 font = getDocument()->getNodeFontIndex( _handle._dataIndex );
    lUInt16 fntIndex = getDocument()->_fontMap.get( style );
    if ( fntIndex==0 ) {
        css_style_ref_t s = getDocument()->_styles.get( style );
        if ( s.isNull() ) {
            CRLog::error("style not found for index %d", style);
            s = getDocument()->_styles.get( style );
        }
        LVFontRef fnt = ::getFont(this, s.get(), getDocument()->getFontContextDocIndex(), docFragmentIdx);
        fntIndex = (lUInt16)getDocument()->_fonts.cache( fnt );
        if ( fnt.isNull() ) {
            CRLog::error("font not found for style!");
            return false;
        } else {
            getDocument()->_fontMap.set(style, fntIndex);
        }
        if ( font != 0 ) {
            if ( font!=fntIndex ) // ???
                getDocument()->_fonts.release(font);
        }
        getDocument()->setNodeFontIndex( _handle._dataIndex, fntIndex);
        return true;
    } else {
        if ( font!=fntIndex )
            getDocument()->_fonts.addIndexRef( fntIndex );
    }
    if ( fntIndex<=0 ) {
        CRLog::error("font caching failed for style!");
        return false;;
    } else {
        getDocument()->setNodeFontIndex( _handle._dataIndex, fntIndex);
    }
    return true;
}

void ldomNode::initNodeStyle(int docFragmentIdx)
{
    // assume all parent styles already initialized
    if ( !getDocument()->isDefStyleSet() )
        return;
    if ( isElement() ) {
        if ( getNodeId() == el_DocFragment ) {
            // Style->font resolution is cached below (in initNodeFont()) keyed
            // by style index only, not by DocFragment, so clear it at each
            // DocFragment boundary: a style shared with a prior DocFragment must
            // not reuse a font that was resolved under that other DocFragment's
            // @font-face scope.
            getDocument()->_fontMap.clear();
        }
        if ( isRoot() || getParentNode()->isRoot() )
        {
            setNodeStyle( this,
                getDocument()->getDefaultStyle(),
                getDocument()->getDefaultFont(),
                docFragmentIdx
            );
        }
        else
        {
            ldomNode * parent = getParentNode();

            /* This has never triggered over the years, so trust we don't need it.
             * This might also improve quite a bit TXT documents handling (where
             * the main node may have tens of thousands of <PRE> children, one
             * for each line of the text file.
             *
            // DEBUG TEST
            if ( parent->getChildIndex( getDataIndex() )<0 ) {
                CRLog::error("Invalid parent->child relation for nodes %d->%d", parent->getDataIndex(), getDataIndex() );
            }
            */

            //lvdomElementFormatRec * parent_fmt = node->getParentNode()->getRenderData();
            css_style_ref_t style = parent->getStyle();
            LVFontRef font = parent->getFont();
#if DEBUG_DOM_STORAGE==1
            if ( style.isNull() ) {
                // for debugging
                CRLog::error("NULL style is returned for node <%s> %d level=%d  "
                             "parent <%s> %d level=%d children %d childIndex=%d",
                             LCSTR(getNodeName()), getDataIndex(), getNodeLevel(),
                             LCSTR(parent->getNodeName()), parent->getDataIndex(),
                             parent->getNodeLevel(), parent->getChildCount(), parent->getChildIndex(getDataIndex()) );

                style = parent->getStyle();
            }
#endif
            setNodeStyle( this,
                style,
                font,
                docFragmentIdx
                );
#if DEBUG_DOM_STORAGE==1
            if ( this->getStyle().isNull() ) {
                CRLog::error("NULL style is set for <%s>", LCSTR(getNodeName()) );
                style = this->getStyle();
            }
#endif
        }
    }
}
#endif

bool ldomNode::isBoxingNode( bool orPseudoElem, lUInt16 exceptBoxingNodeId ) const
{
    if( isElement() ) {
        lUInt16 id = getNodeId();
        if( id <= EL_BOXING_END && id >= EL_BOXING_START && id != exceptBoxingNodeId ) {
            return true;
        }
        if ( orPseudoElem && id == el_pseudoElem && exceptBoxingNodeId != el_pseudoElem ) {
            return true;
        }
    }
    return false;
}

ldomNode * ldomNode::getUnboxedParent( lUInt16 exceptBoxingNodeId ) const
{
    ldomNode * parent = getParentNode();
    while ( parent && parent->isBoxingNode(false, exceptBoxingNodeId) )
        parent = parent->getParentNode();
    return parent;
}

// The following 4 methods are mostly used when checking CSS siblings/child
// rules and counting list items siblings: we have them skip pseudoElems by
// using isBoxingNode(orPseudoElem=true).
ldomNode * ldomNode::getUnboxedFirstChild( bool skip_text_nodes, lUInt16 exceptBoxingNodeId ) const
{
    for ( int i=0; i<getChildCount(); i++ ) {
        ldomNode * child = getChildNode(i);
        if ( child && child->isBoxingNode(true, exceptBoxingNodeId) ) {
            child = child->getUnboxedFirstChild( skip_text_nodes, exceptBoxingNodeId );
            // (child will then be NULL if it was a pseudoElem)
        }
        if ( child && (!skip_text_nodes || !child->isText()) )
            return child;
    }
    return NULL;
}

ldomNode * ldomNode::getUnboxedLastChild( bool skip_text_nodes, lUInt16 exceptBoxingNodeId ) const
{
    for ( int i=getChildCount()-1; i>=0; i-- ) {
        ldomNode * child = getChildNode(i);
        if ( child && child->isBoxingNode(true, exceptBoxingNodeId) ) {
            child = child->getUnboxedLastChild( skip_text_nodes, exceptBoxingNodeId );
        }
        if ( child && (!skip_text_nodes || !child->isText()) )
            return child;
    }
    return NULL;
}

/* For reference, a non-recursive node subtree walker:
    ldomNode * n = topNode;
    if ( n && n->getChildCount() > 0 ) {
        int index = 0;
        n = n->getChildNode(index);
        while ( true ) {
            // Check the node only the first time we meet it (index == 0) and
            // not when we get back to it from a child to process next sibling
            if ( index == 0 ) {
                // Check n, process it, return it...
            }
            // Process next child
            if ( index < n->getChildCount() ) {
                n = n->getChildNode(index);
                index = 0;
                continue;
            }
            // No more child, get back to parent and have it process our sibling
            index = n->getNodeIndex() + 1;
            n = n->getParentNode();
            if ( n == topNode && index >= n->getChildCount() )
                break; // back to top node and all its children visited
        }
    }
*/

ldomNode * ldomNode::getUnboxedNextSibling( bool skip_text_nodes, lUInt16 exceptBoxingNodeId ) const
{
    // We use a variation of the above non-recursive node subtree walker,
    // but with an arbitrary starting node (this) inside the unboxed_parent
    // tree, and checks to not walk down non-boxing nodes - but still
    // walking up any node (which ought to be a boxing node).
    ldomNode * unboxed_parent = getUnboxedParent(exceptBoxingNodeId); // don't walk outside of it
    if ( !unboxed_parent )
        return NULL;
    ldomNode * n = (ldomNode *) this;
    int index = 0;
    bool node_entered = true; // bootstrap loop
    // We may meet a same node as 'n' multiple times:
    // - once with node_entered=false and index being its real position inside
    //   its parent children collection, and we'll be "entering" it
    // - once with node_entered=true and index=0, meaning we have "entered" it to
    //   check if it's a candidate, and to possibly go on checking its own children.
    // - once when back from its children, with node_entered=false and index
    //   being that previous child index + 1, to go process its next sibling
    //   (or parent if no more sibling)
    while ( true ) {
        // printf("      %s\n", LCSTR(ldomXPointer(n,0).toStringV1()));
        if ( node_entered && n != this ) { // Don't check the starting node
            // Check if this node is a candidate
            if ( n->isText() ) { // Text nodes are not boxing nodes
                if ( !skip_text_nodes )
                    return n;
            }
            else if ( !n->isBoxingNode(true, exceptBoxingNodeId) ) // Not a boxing node nor pseudoElem
                return n;
            // Otherwise, this node is a boxing node (or a text node or a pseudoElem
            // with no child, and we'll get back to its parent)
        }
        // Enter next node, and re-loop to have it checked
        // - if !node_entered : n is the parent and index points to the next child
        //   we want to check
        // - if n->isBoxingNode() (and node_entered=true, and index=0): enter the first
        //   child of this boxingNode (not if pseudoElem, that doesn't box anything)
        if ( (!node_entered || n->isBoxingNode(false, exceptBoxingNodeId)) && index < n->getChildCount() ) {
            n = n->getChildNode(index);
            index = 0;
            node_entered = true;
            continue;
        }
        // No more sibling/child to check, get back to parent and have it
        // process n's next sibling
        index = n->getNodeIndex() + 1;
        n = n->getParentNode();
        node_entered = false;
        if ( n == unboxed_parent && index >= n->getChildCount() ) {
            // back to real parent node and no more child to check
            break;
        }
    }
    return NULL;
}

ldomNode * ldomNode::getUnboxedPrevSibling( bool skip_text_nodes, lUInt16 exceptBoxingNodeId ) const
{
    // Similar to getUnboxedNextSibling(), but walking backward
    ldomNode * unboxed_parent = getUnboxedParent(exceptBoxingNodeId);
    if ( !unboxed_parent )
        return NULL;
    ldomNode * n = (ldomNode *) this;
    int index = 0;
    bool node_entered = true; // bootstrap loop
    while ( true ) {
        // printf("      %s\n", LCSTR(ldomXPointer(n,0).toStringV1()));
        if ( node_entered && n != this ) {
            if ( n->isText() ) {
                if ( !skip_text_nodes )
                    return n;
            }
            else if ( !n->isBoxingNode(true, exceptBoxingNodeId) )
                return n;
        }
        if ( (!node_entered || n->isBoxingNode(false, exceptBoxingNodeId)) && index >= 0 && index < n->getChildCount() ) {
            n = n->getChildNode(index);
            index = n->getChildCount() - 1;
            node_entered = true;
            continue;
        }
        index = n->getNodeIndex() - 1;
        n = n->getParentNode();
        node_entered = false;
        if ( n == unboxed_parent && index < 0 ) {
            break;
        }
    }
    return NULL;
}

/// for display:list-item node, get marker
bool ldomNode::getNodeListMarker( int & counterValue, lString32 & marker, int & markerWidth )
{
#if BUILD_LITE!=1
    marker.clear();
    markerWidth = 0;
    lString32 suffix;
    bool bidi_wrap_marker = false;;

    css_style_ref_t s = getStyle();
    if ( s.isNull() )
        return false;
    bool is_list_style_position_inside = s->list_style_position == css_lsp_inside;
    css_list_style_type_t list_type = s->list_style_type;

    // Get this node marker text value
    switch ( list_type ) {

    // Unordered list types:
    // For these 3, We use the same Unicode symbols as Firefox.
    // We'll be picking these glyphs from FreeSans: they don't have much left and right spacing,
    // so use a larger space after (EN SPACE) with both list-style-position: inside and outside.
    case css_lst_inherit: // should not happen, but treat as disc)
    case css_lst_disc:
        marker = U"\x2022"; // BULLET
        suffix = U"\x2002"; // EN-SPACE
        break;
    case css_lst_circle:
        marker = U"\x25E6"; // WHITE BULLET
        suffix = U"\x2002"; // EN-SPACE
        break;
    case css_lst_square:
        marker = U"\x25AA"; // BLACK SMALL SQUARE
        suffix = U"\x2002"; // EN-SPACE
        break;
    case css_lst_none:
        // No space should be used whether inside or outside. If outside, some spacing
        // might be generated by siblings with non-none type.
        // So, return "" and a width of 0.
        return true;
        break;
    // end of unordered list types

    // Ordered list types: we need to find its position among its sibling to get its value
    case css_lst_decimal:
    case css_lst_lower_roman:
    case css_lst_upper_roman:
    case css_lst_lower_alpha:
    case css_lst_upper_alpha:
        // Get its index number (counterValue)
        do {
            // If this element has a valid value then use it avoiding a walk.
            lString32 el_value = getAttributeValue(attr_value);
            if ( !el_value.empty() ) {
                int el_ivalue;
                if ( el_value.atoi(el_ivalue) ) {
                    counterValue = el_ivalue;
                    break;
                }
            }

            // The UL > LI parent-child chain may have had some of our Boxing elements inserted
            ldomNode * parent = getUnboxedParent();

            // See if parent has a 'reversed' attribute.
            int increment = parent->hasAttribute(attr_reversed) ? -1 : +1;

            // If the caller passes in a non-zero counter then it is assumed
            // have been already calculated and have the value of the prior
            // element of a walk. There may be a redundant recalculation in
            // the case of zero.
            if ( counterValue != 0 ) {
                counterValue += increment;
                break;
            }

            // See if parent has a valid 'start' attribute.
            // https://www.w3.org/TR/html5/grouping-content.html#the-ol-element
            // "The start attribute, if present, must be a valid integer giving the ordinal value of the first list item."
            lString32 start_value = parent->getAttributeValue(attr_start);
            int istart;
            if ( !start_value.empty() && start_value.atoi(istart) )
                counterValue = istart;
            else if ( increment > 0 )
                counterValue = 1;
            else  {
                // For a reversed ordering the default start is equal to the
                // number of child elements.
                counterValue = 0;

                ldomNode * sibling = parent->getUnboxedFirstChild(true);
                while ( sibling ) {
                    css_style_ref_t cs = sibling->getStyle();
                    if ( cs.isNull() ) { // Should not happen, but let's be sure
                        if ( sibling == this )
                            break;
                        sibling = sibling->getUnboxedNextSibling(true);
                        continue;
                    }
                    if ( cs->display != css_d_list_item_block && cs->display != css_d_list_item_legacy) {
                        // Alien element among list item nodes, skip it to not mess numbering
                        if ( sibling == this ) // Should not happen, but let's be sure
                            break;
                        sibling = sibling->getUnboxedNextSibling(true);
                        continue;
                    }
                    counterValue++;
                    sibling = sibling->getUnboxedNextSibling(true); // skip text nodes
                }
            }

            // iterate parent's real children from start up to this node
            counterValue -= increment;
            ldomNode * sibling = parent->getUnboxedFirstChild(true);
            while ( sibling ) {
                css_style_ref_t cs = sibling->getStyle();
                if ( cs.isNull() ) { // Should not happen, but let's be sure
                    if ( sibling == this )
                        break;
                    sibling = sibling->getUnboxedNextSibling(true);
                    continue;
                }
                if ( cs->display != css_d_list_item_block && cs->display != css_d_list_item_legacy) {
                    // Alien element among list item nodes, skip it to not mess numbering
                    if ( sibling == this ) // Should not happen, but let's be sure
                        break;
                    sibling = sibling->getUnboxedNextSibling(true);
                    continue;
                }

                // Count advances irrespective of the list style.
                counterValue += increment;

                // See if it has a 'value' attribute that overrides the incremented value
                // https://www.w3.org/TR/html5/grouping-content.html#the-li-element
                // "The value attribute, if present, must be a valid integer giving the ordinal value of the list item."
                lString32 value = sibling->getAttributeValue(attr_value);
                if ( !value.empty() ) {
                    int ivalue;
                    if ( value.atoi(ivalue) )
                        counterValue = ivalue;
                }
                if ( sibling == this )
                    break;
                sibling = sibling->getUnboxedNextSibling(true); // skip text nodes
            }
        } while (0);

        // Compute the text string (marker) for the index number for the style type used
        static const char * lower_roman[] = {"i", "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix",
                                             "x", "xi", "xii", "xiii", "xiv", "xv", "xvi", "xvii", "xviii", "xix",
                                         "xx", "xxi", "xxii", "xxiii"};
        switch (list_type) {
        default:
        case css_lst_decimal:
            marker = lString32::itoa(counterValue);
            break;
        case css_lst_lower_roman:
            if (counterValue > 0 &&
                counterValue - 1 < (int)(sizeof(lower_roman) / sizeof(lower_roman[0])))
                marker = lString32(lower_roman[counterValue-1]);
            else
                marker = lString32::itoa(counterValue); // fallback to simple counter
            break;
        case css_lst_upper_roman:
            if (counterValue > 0 &&
                counterValue - 1 < (int)(sizeof(lower_roman) / sizeof(lower_roman[0])))
                marker = lString32(lower_roman[counterValue-1]);
            else
                marker = lString32::itoa(counterValue); // fallback to simple digital counter
            marker.uppercase();
            break;
        case css_lst_lower_alpha:
            if ( counterValue > 0 && counterValue<=26 )
                marker.append(1, (lChar32)('a' + counterValue - 1));
            else
                marker = lString32::itoa(counterValue); // fallback to simple digital counter
            break;
        case css_lst_upper_alpha:
            if ( counterValue > 0 && counterValue<=26 )
                marker.append(1, (lChar32)('A' + counterValue - 1));
            else
                marker = lString32::itoa(counterValue); // fallback to simple digital counter
            break;
        } // end of inner small "switch ( list_type )"

        // For these ordered list type, a dot and a space should be appended.
        if ( is_list_style_position_inside ) {
            // The marker will be prepended and will end up inline with the content text:
            // use a regular space so it feels like part of the first sentence.
            suffix = U". "; // dot + SPACE
        }
        else {
            // Spaces can have very different widths across fonts, and using regular space
            // may feel really narrow or wide depending on the font. Experimenting with
            // various Unicode fixed width spaces, "EN SPACE" looks good and consistent:
            // it makes the separation noticable but not excessive (we use the same for
            // dict/circle/square)
            suffix = U".\x2002"; // dot + EN-SPACE
        }
        // The dot should be displayed between the marker and the content, which may need
        // some help with RTL.
        // For example, with RTL, using some LTR list marker with type "lower-roman"
        //   "xiv.  some text"
        // should be rendered:
        //   "some text  .xiv"
        // Without anything specific, the BiDi algorithm could render it as:
        //   "some test  xiv."
        // To prevent this, we should wrap for BiDi the marker and append the dot outside the wrap.
        // So, wrap with FSI (FIRST STRONG ISOLATE) and PDI (POP DIRECTIONAL ISOLATE).
        bidi_wrap_marker = true;
        // This wrapping with FSI / PDI has also the nice effect of avoiding kerning
        // between the last digit and the dot (without it, with some fonts like Capita,
        // even with tabular-nums, we could get "267." shorter than "268." because
        // kerning would move the dot under the "7"): lvtextfm considers these bidi
        // marks as LCHAR_IS_TO_IGNORE and will consider each segment individually,
        // preventing FreeType or Harfbuzz to do any kerning.
        // It is to be noted that FSI/PDI will *not* activate the expensive use of
        // fribidi in lvtextfm.cpp as they are just wrappers and not RTL chars.
        break;
    // end of ordered list types

    } // end of outer big "switch ( list_type )"

    // Measure this marker with the font used for drawing it, to get its width
    bool res = false;
    LVFontRef font = getFont();
    if ( !font.isNull() ) {
        TextLangCfg * lang_cfg = TextLangMan::getTextLangCfg( this );
        // For some list style types, some variation or alternative font can be preferred
        if ( list_type == css_lst_decimal ) {
            font = font->getDecimalListItemFont();
        }
        else if ( list_type == css_lst_disc || list_type == css_lst_circle || list_type == css_lst_square ) {
            font = font->getBulletListItemFont();
        }
        // Alas font->getTextWidth() is not able to ignore the Bidi marks, unlike
        // lvtextfm that will be used to draw the marker. So, we need to measure
        // the marker without bidi marks, and then the suffix (measuring the
        // concatenation could trigger some kerning, which will not happen at
        // drawing time, and could be too large).
        if ( bidi_wrap_marker ) {
            markerWidth  = font->getTextWidth(marker.c_str(), marker.length(), lang_cfg);
            markerWidth += font->getTextWidth(suffix.c_str(), suffix.length(), lang_cfg);
            // Make out the single final marker string
            marker = U"\x2068" + marker + U"\x2069" + suffix; // FSI + marker + PDI + suffix
        }
        else {
            marker = marker + suffix;
            markerWidth  = font->getTextWidth(marker.c_str(), marker.length(), lang_cfg);
        }
        res = true;
    }
    else {
        marker.clear();
    }
    return res;
#else
    marker = cs32("*");
    return true;
#endif
}

/// walks up from this node to the nearest DocFragment ancestor and returns
/// its sibling index, or -1 if none is found
int ldomNode::getDocFragmentIdx() const
{
    ASSERT_NODE_NOT_NULL;
    for ( const ldomNode * n = this; n && !n->isNull() && !n->isRoot(); n = n->getParentNode() ) {
        if ( n->getNodeId() == el_DocFragment )
            return n->getNodeIndex();
    }
    return -1;
}

/// returns first child node
ldomNode * ldomNode::getFirstChild() const
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
#if BUILD_LITE!=1
        if ( !isPersistent() ) {
#endif
            tinyElement * me = NPELEM;
            if ( me->_children.length() )
                return getDocument()->getTinyNode(me->_children[0]);
#if BUILD_LITE!=1
        } else {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            if ( me->childCount )
                return getDocument()->getTinyNode(me->children[0]);
        }
#endif
    }
    return NULL;
}

/// returns last child node
ldomNode * ldomNode::getLastChild() const
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
#if BUILD_LITE!=1
        if ( !isPersistent() ) {
#endif
            tinyElement * me = NPELEM;
            if ( me->_children.length() )
                return getDocument()->getTinyNode(me->_children[me->_children.length()-1]);
#if BUILD_LITE!=1
        } else {
            ElementDataStorageItem * me = getDocument()->_elemStorage.getElem( _data._pelem_addr );
            if ( me->childCount )
                return getDocument()->getTinyNode(me->children[me->childCount-1]);
        }
#endif
    }
    return NULL;
}

/// removes and deletes last child element
void ldomNode::removeLastChild()
{
    ASSERT_NODE_NOT_NULL;
    if ( hasChildren() ) {
        ldomNode * lastChild = removeChild( getChildCount() - 1 );
        lastChild->destroy();
    }
}

/// add child
void ldomNode::addChild( lInt32 childNodeIndex )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    if ( isPersistent() )
        modify(); // convert to mutable element
    tinyElement * me = NPELEM;
    me->_children.add( childNodeIndex );
}

bool ldomNode::removeStandaloneWhitespaceTextChildrenInMixedContent( bool handleFloating )
{
#if BUILD_LITE!=1
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return false;
    // In mixed block/inline content, most inline runs are often just whitespace
    // separators between block siblings (typical HTML pretty-printing). The
    // legacy autoboxChildren() path would later remove them one by one from the
    // middle of a potentially huge _children array, which is quadratic. Compact
    // them in one pass here, now that styles and rendMethods tell us whether
    // such whitespace is really ignorable in this context.
    tinyElement * me = isPersistent() ? NULL : NPELEM;
    int childCount = getChildCount();
    if ( childCount == 0 )
        return false;
    LVArray<lInt32> keptChildren;
    bool compacting = false;
    for ( int i=0; i<childCount; ) {
        ldomNode * node = getChildNode(i);
        if ( node->isWhitespaceText() ) {
            int j = i;
            while ( j+1 < childCount && getChildNode(j+1)->isWhitespaceText() )
                j++;
            ldomNode * prev = i > 0 ? getChildNode(i-1) : NULL;
            ldomNode * next = j+1 < childCount ? getChildNode(j+1) : NULL;
            bool prevInlineish = prev && ( isInlineNode(prev) || (handleFloating && isFloatingNode(prev)) );
            bool nextInlineish = next && ( isInlineNode(next) || (handleFloating && isFloatingNode(next)) );
            // Keep whitespace only when it sits between inline-ish siblings.
            // Leading/trailing whitespace around such runs, and whitespace
            // between block siblings, would be trimmed or removed later by
            // autoboxChildren(); doing it in one pass avoids many costly
            // middle-of-array removals on huge child collections.
            bool keepRun = prevInlineish && nextInlineish && ( isInlineNode(prev) || isInlineNode(next) );
            if ( keepRun ) {
                if ( compacting ) {
                    for ( int k=i; k<=j; k++ )
                        keptChildren.add( me->_children[k] );
                }
            }
            else {
                if ( !compacting ) {
                    // Keep the common no-removal path cheap: delay both modify()
                    // and temporary array allocation until we have found the
                    // first whitespace run that should really be dropped.
                    if ( !me ) {
                        modify();
                        me = NPELEM;
                    }
                    compacting = true;
                    keptChildren.reserve(childCount);
                    for ( int k=0; k<i; k++ )
                        keptChildren.add( me->_children[k] );
                }
                for ( int k=i; k<=j; k++ )
                    getChildNode(k)->destroy();
            }
            i = j + 1;
            continue;
        }
        if ( compacting )
            keptChildren.add( me->_children[i] );
        i++;
    }
    if ( compacting ) {
        me->_children = keptChildren;
        return true;
    }
    return false;
#else
    CR_UNUSED(handleFloating);
    return false;
#endif
}

/// move range of children startChildIndex to endChildIndex inclusively to specified element
void ldomNode::moveItemsTo( ldomNode * destination, int startChildIndex, int endChildIndex )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return;
    if ( isPersistent() )
        modify();

#ifdef TRACE_AUTOBOX
    CRLog::debug( "moveItemsTo() invoked from %d to %d", getDataIndex(), destination->getDataIndex() );
#endif
    //if ( getDataIndex()==INDEX2 || getDataIndex()==INDEX1) {
    //    CRLog::trace("nodes from element %d are being moved", getDataIndex());
    //}
/*#ifdef _DEBUG
    if ( !_document->checkConsistency( false ) )
        CRLog::error("before moveItemsTo");
#endif*/
    int len = endChildIndex - startChildIndex + 1;
    tinyElement * me = NPELEM;
    for ( int i=0; i<len; i++ ) {
        ldomNode * item = getChildNode( startChildIndex );
        //if ( item->getDataIndex()==INDEX2 || item->getDataIndex()==INDEX1 ) {
        //    CRLog::trace("node %d is being moved", item->getDataIndex() );
        //}
        me->_children.remove( startChildIndex ); // + i
        item->setParentNode(destination);
        destination->addChild( item->getDataIndex() );
    }
    destination->persist();
    // TODO: renumber rest of children in necessary
/*#ifdef _DEBUG
    if ( !_document->checkConsistency( false ) )
        CRLog::error("after moveItemsTo");
#endif*/

}

/// find child element by tag id
ldomNode * ldomNode::findChildElement( lUInt16 nsid, lUInt16 id, int index )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return NULL;
    ldomNode * res = NULL;
    int k = 0;
    int childCount = getChildCount();
    for ( int i=0; i<childCount; i++ )
    {
        ldomNode * p = getChildNode( i );
        if ( !p->isElement() )
            continue;
        if ( p->getNodeId() == id && ( (p->getNodeNsId() == nsid) || (nsid==LXML_NS_ANY) ) )
        {
            if ( k==index || index==-1 ) {
                res = p;
                break;
            }
            k++;
        }
    }
    if (!res) //  || (index==-1 && k>1)  // DON'T CHECK WHETHER OTHER ELEMENTS EXIST
        return NULL;
    return res;
}

/// find child element by id path
ldomNode * ldomNode::findChildElement( lUInt16 idPath[] )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return NULL;
    ldomNode * elem = this;
    for ( int i=0; idPath[i]; i++ ) {
        elem = elem->findChildElement( LXML_NS_ANY, idPath[i], -1 );
        if ( !elem )
            return NULL;
    }
    return elem;
}

/// inserts child element
ldomNode * ldomNode::insertChildElement( lUInt32 index, lUInt16 nsid, lUInt16 id )
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        if ( isPersistent() )
            modify();
        tinyElement * me = NPELEM;
        if (index>(lUInt32)me->_children.length())
            index = me->_children.length();
        ldomNode * node = getDocument()->allocTinyElement( this, nsid, id );
        me->_children.insert( index, node->getDataIndex() );
        return node;
    }
    readOnlyError();
    return NULL;
}

/// inserts child element
ldomNode * ldomNode::insertChildElement( lUInt16 id )
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        if ( isPersistent() )
            modify();
        ldomNode * node = getDocument()->allocTinyElement( this, LXML_NS_NONE, id );
        NPELEM->_children.insert( NPELEM->_children.length(), node->getDataIndex() );
        return node;
    }
    readOnlyError();
    return NULL;
}

/// inserts child text
ldomNode * ldomNode::insertChildText( lUInt32 index, const lString32 & value )
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        if ( isPersistent() )
            modify();
        tinyElement * me = NPELEM;
        if (index>(lUInt32)me->_children.length())
            index = me->_children.length();
#if !defined(USE_PERSISTENT_TEXT) || BUILD_LITE==1
        ldomNode * node = getDocument()->allocTinyNode( NT_TEXT );
        lString8 s8 = UnicodeToUtf8(value);
        node->_data._text_ptr = new ldomTextNode(_handle._dataIndex, s8);
#else
        ldomNode * node = getDocument()->allocTinyNode( NT_PTEXT );
        //node->_data._ptext_addr._parentIndex = _handle._dataIndex;
        lString8 s8 = UnicodeToUtf8(value);
        node->_data._ptext_addr = getDocument()->_textStorage.allocText( node->_handle._dataIndex, _handle._dataIndex, s8 );
#endif
        me->_children.insert( index, node->getDataIndex() );
        return node;
    }
    readOnlyError();
    return NULL;
}

/// inserts child text
ldomNode * ldomNode::insertChildText( const lString32 & value )
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        if ( isPersistent() )
            modify();
        tinyElement * me = NPELEM;
#if !defined(USE_PERSISTENT_TEXT) || BUILD_LITE==1
        ldomNode * node = getDocument()->allocTinyNode( NT_TEXT );
        lString8 s8 = UnicodeToUtf8(value);
        node->_data._text_ptr = new ldomTextNode(_handle._dataIndex, s8);
#else
        ldomNode * node = getDocument()->allocTinyNode( NT_PTEXT );
        lString8 s8 = UnicodeToUtf8(value);
        node->_data._ptext_addr = getDocument()->_textStorage.allocText( node->_handle._dataIndex, _handle._dataIndex, s8 );
#endif
        me->_children.insert( me->_children.length(), node->getDataIndex() );
        return node;
    }
    readOnlyError();
    return NULL;
}

/// inserts child text
ldomNode * ldomNode::insertChildText(const lString8 & s8, bool before_last_child)
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        if ( isPersistent() )
            modify();
        tinyElement * me = NPELEM;
#if !defined(USE_PERSISTENT_TEXT) || BUILD_LITE==1
        ldomNode * node = getDocument()->allocTinyNode( NT_TEXT );
        node->_data._text_ptr = new ldomTextNode(_handle._dataIndex, s8);
#else
        ldomNode * node = getDocument()->allocTinyNode( NT_PTEXT );
        node->_data._ptext_addr = getDocument()->_textStorage.allocText( node->_handle._dataIndex, _handle._dataIndex, s8 );
#endif
        int index = me->_children.length();
        if ( before_last_child && index > 0 )
            index--;
        me->_children.insert( index, node->getDataIndex() );
        return node;
    }
    readOnlyError();
    return NULL;
}

/// remove child
ldomNode * ldomNode::removeChild( lUInt32 index )
{
    ASSERT_NODE_NOT_NULL;
    if  ( isElement() ) {
        if ( isPersistent() )
            modify();
        lUInt32 removedIndex = NPELEM->_children.remove(index);
        ldomNode * node = getTinyNode( removedIndex );
        return node;
    }
    readOnlyError();
    return NULL;
}

/// creates stream to read base64 encoded data from element
LVStreamRef ldomNode::createBase64Stream()
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return LVStreamRef();
#define DEBUG_BASE64_IMAGE 0
#if DEBUG_BASE64_IMAGE==1
    lString32 fname = getAttributeValue( attr_id );
    lString8 fname8 = UnicodeToUtf8( fname );
    LVStreamRef ostream = LVOpenFileStream( fname.empty() ? U"image.png" : fname.c_str(), LVOM_WRITE );
    printf("createBase64Stream(%s)\n", fname8.c_str());
#endif
    LVStream * stream = new LVBase64NodeStream( this );
    if ( stream->GetSize()==0 )
    {
#if DEBUG_BASE64_IMAGE==1
        printf("    cannot create base64 decoder stream!!!\n");
#endif
        delete stream;
        return LVStreamRef();
    }
    LVStreamRef istream( stream );

#if DEBUG_BASE64_IMAGE==1
    LVPumpStream( ostream, istream );
    istream->SetPos(0);
#endif

    return istream;
}

#if BUILD_LITE!=1

class NodeImageProxy : public LVImageSource
{
    ldomNode * _node;
    lString32 _refName;
    int _dx;
    int _dy;
    bool _is_invalid;
    bool _is_scalable;
public:
    NodeImageProxy( ldomNode * node, lString32 refName, int dx, int dy, bool is_invalid=false, bool is_scalable=false )
        : _node(node), _refName(refName), _dx(dx), _dy(dy), _is_invalid(is_invalid), _is_scalable(is_scalable)
    {

    }

    virtual ldomDocument * GetSourceDocument()
    {
        return _node ? _node->getDocument() : NULL;
    }
    virtual ldomNode * GetSourceNode()
    {
        return _node;
    }
    virtual LVStream * GetSourceStream()
    {
        return NULL;
    }

    LVImageSourceRef _GetImageSource(bool assume_valid) {
        if ( _node->getNodeId() == el_svg ) {
            LVStreamRef stream = LVCreateMemoryStream(NULL, 0, false, LVOM_WRITE);
            writeSVGNode( stream.get(), _node);
            stream->Seek(0, LVSEEK_SET, NULL);
            return LVCreateStreamImageSource(stream, _node?_node->getDocument():NULL, _node, assume_valid );
        }
        return _node->getDocument()->getObjectImageSource(_refName, _node, assume_valid);
    }
    virtual LVImageSourceRef GetImageSource() {
        if ( _is_invalid )
            return LVImageSourceRef();
        // We use assume_valid=false, so LVCreateStreamImageSource() will decode
        // it (without giving a callback) and get its width/height ready to use
        // (as this is mostly only called by users of Render()).
        return _GetImageSource(false);
    }

    bool   IsInvalid() const { return _is_invalid; }
    virtual bool   IsScalable() const { return _is_scalable; }
    virtual void   Compact() { }
    virtual int    GetWidth() const { return _dx; }
    virtual int    GetHeight() const { return _dy; }
    virtual bool   Decode( LVImageDecoderCallback * callback )
    {
        if ( _is_invalid )
            return false;
        LVImageSourceRef img = _GetImageSource(true); // no need for a first decode
        if ( img.isNull() )
            return false;
        return img->Decode(callback);
    }
    virtual ~NodeImageProxy()
    {

    }
};

bool ldomNode::isImage() const
{
    // Our list of element ids that are considered is_object is stable,
    // so no need to use getElementTypePtr()->is_object
    switch (getNodeId()) {
        case el_img:
        case el_image:
        case el_embed:
            return true;
        case el_object:
            {
            // <object> can have some inner content, that should be shown when not
            // supported, ie. <object data="..."><p>unsupported video</p></object>.
            // (Using getObjectImageSource() to check if valid would return
            // a LVDummyImageSource if not, which would not help here.)
            lString32 type = getAttributeValueLC(attr_type);
            if ( IsDrawableImageType(type) )
                return true;
            // Otherwise, if it has children, don't consider it as an image so its
            // inner content can be displayed (we can't use hasNonEmptyInline() as
            // it may call isImage())
            if ( getChildCount() > 0 )
                return false;
            // If no inner content, have it displayed as a LVDummyImageSource
            // so we can see there is something there
            return true;
            }
        case el_svg:
            // Let <svg> be handled as text when in legacy rendering mode
            // (this can allow fulltext search in SVG text content)
            return BLOCK_RENDERING_N(this, ENHANCED);
        default:
            return false;
    }
}

/// returns object image ref name
lString32 ldomNode::getObjectImageRefName(bool percentDecode)
{
    if (!isElement())
        return lString32::empty_str;
    //printf("ldomElement::getObjectImageSource() ... ");
    if (!isImage())
        return lString32::empty_str;

    lString32 refName = getAttributeValue( ns_xlink, attr_href );
    if ( refName.empty() )
        refName = getAttributeValue( ns_l, attr_href );
    if ( refName.empty() )
        refName = getAttributeValue( LXML_NS_ANY, attr_href ); //LXML_NS_NONE
    if ( refName.empty() )
        refName = getAttributeValue( LXML_NS_ANY, attr_src ); // <image src="ref"/>, <embed src="ref" type="image/svg+xml"/>
    if ( refName.empty() )
        refName = getAttributeValue( LXML_NS_ANY, attr_data ); // <object data="ref" type="image/svg+xml">
    if (refName.empty()) {
        lString32 recindex = getAttributeValue( LXML_NS_ANY, attr_recindex );
        if (!recindex.empty()) {
            int n;
            if (recindex.atoi(n)) {
                refName = lString32(MOBI_IMAGE_NAME_PREFIX) + fmt::decimal(n);
                //CRLog::debug("get mobi image %s", LCSTR(refName));
            }
        }
//        else {
//            for (int k=0; k<getAttrCount(); k++) {
//                CRLog::debug("attr %s=%s", LCSTR(getAttributeName(k)), LCSTR(getAttributeValue(getAttributeName(k).c_str())));
//            }
//        }
    }
    if ( refName.length()<2 )
        return lString32::empty_str;
    if (percentDecode)
        refName = DecodeHTMLUrlString(refName);
    return refName;
}


/// returns object image stream
LVStreamRef ldomNode::getObjectImageStream()
{
    if ( getNodeId() == el_svg ) {
        LVStreamRef stream = LVCreateMemoryStream(NULL, 0, false, LVOM_WRITE);
        writeSVGNode( stream.get(), this);
        stream->Seek(0, LVSEEK_SET, NULL);
        return stream;
    }
    lString32 refName = getObjectImageRefName();
    if ( refName.empty() )
        return LVStreamRef();
    return getDocument()->getObjectImageStream( refName );
}


/// returns object image source
LVImageSourceRef ldomNode::getObjectImageSource()
{
    LVImageSourceRef ref;
    if ( getNodeId() == el_svg ) {
        lString32 refName = ldomXPointer(this, 0).toStringV2(); // dummy unique refname
        ref = getDocument()->_urlImageMap.get(refName);
        if (!ref.isNull()) {
            if ( ((NodeImageProxy*)ref.get())->IsInvalid() )
                return LVImageSourceRef();
            return ref;
        }
        LVStreamRef stream = LVCreateMemoryStream(NULL, 0, false, LVOM_WRITE);
        writeSVGNode( stream.get(), this);
        /* To see the resulting serialized <svg>:
            int size = stream->GetSize(); LVArray<char> buf( size+1, '\0' );
            stream->Seek(0, LVSEEK_SET, NULL); stream->Read( buf.get(), size, NULL );
            buf[size] = 0; lString8 svg = lString8( buf.get() );
            printf("svg: %s\n", svg.c_str());
        */
        stream->Seek(0, LVSEEK_SET, NULL);
        ref = LVCreateStreamImageSource( stream, getDocument(), this );
        int dx = 0;
        int dy = 0;
        if (!ref.isNull()) {
            dx = ref->GetWidth();
            dy = ref->GetHeight();
        }
        ref = LVImageSourceRef( new NodeImageProxy(this, refName, dx, dy, ref.isNull(), ref.isNull()?false:ref->IsScalable()) );
        getDocument()->_urlImageMap.set( refName, ref );
        if ( ((NodeImageProxy*)ref.get())->IsInvalid() )
            return LVImageSourceRef();
        return ref;
    }
    lString32 refName = getObjectImageRefName(true);
    if ( refName.empty() )
        return ref;
    ref = getDocument()->_urlImageMap.get(refName);
    if (!ref.isNull()) {
        if ( ((NodeImageProxy*)ref.get())->IsInvalid() )
            return LVImageSourceRef();
        return ref;
    }
    // we should also try without percent decoding (for fb3, but may happen with bad other documents)
    lString32 altrefName = getObjectImageRefName(false);
    if ( altrefName.empty() )
        return ref;
    if ( altrefName != refName ) {
        ref = getDocument()->_urlImageMap.get(altrefName);
        if (!ref.isNull()) {
            if ( ((NodeImageProxy*)ref.get())->IsInvalid() )
                return LVImageSourceRef();
            return ref;
        }
    }
    ref = getDocument()->getObjectImageSource( refName, this );
    if (ref.isNull() && altrefName != refName ) {
        ref = getDocument()->getObjectImageSource( altrefName, this );
        if (!ref.isNull()) {
            refName = altrefName;
        }
    }
    int dx = 0;
    int dy = 0;
    if (!ref.isNull()) {
        dx = ref->GetWidth();
        dy = ref->GetHeight();
    }
    ref = LVImageSourceRef( new NodeImageProxy(this, refName, dx, dy, ref.isNull(), ref.isNull()?false:ref->IsScalable()) );
    getDocument()->_urlImageMap.set( refName, ref );
    if ( ((NodeImageProxy*)ref.get())->IsInvalid() )
        return LVImageSourceRef();
    return ref;
}

/// register embedded document fonts in font manager, if any exist in document
/// note: currently only called from loadCacheFileContent(), to re-register fonts
/// deserialized from the cache file's _fontList
void ldomDocument::registerEmbeddedFonts()
{
    if (_fontList.empty())
        return;
    int list = _fontList.length();
    for (int i = 0; i < list; i++) {
        LVEmbeddedFontDef *item = _fontList.get(i);
        lString32 url = item->getUrl();
        lString8 face = item->getFace();
        if (face.empty()) {
            for (int a=i+1;a<list;a++){
                lString8 tmp=_fontList.get(a)->getFace();
                if (!tmp.empty()) {face=tmp;break;}
            }
        }
        if (url.empty()) {
            continue;
        }
        if (item->getIsLocal()) {
            // @font-face { font-family: face; src: local("url"); }
            // url names an already-installed system font; alias `face` to it,
            // scoped to the DocFragment that originally declared it.
            if (!fontMan->RegisterDocumentFontAlias(getDocIndex(), face, UnicodeToLocal(url), item->getDocFragmentIdx())) {
                //CRLog::error("Failed to find local font face: %s referenced by font-face %s", LCSTR(url), face.c_str());
            }
            continue;
        }
        if (url.startsWithNoCase(lString32("res://")) || url.startsWithNoCase(lString32("file://"))) {
            // @font-face { font-family: face; src: url("res://...") or url("file://..."); }
            // url points to a font file outside the document container (e.g. a KOReader resource).
            if (!fontMan->RegisterExternalFont(getDocIndex(), item->getUrl(), item->getFace(), item->getWeight(), item->getWidth(), item->getItalic(), item->getDocFragmentIdx())) {
                //CRLog::error("Failed to register external font face: %s file: %s", item->getFace().c_str(), LCSTR(item->getUrl()));
            }
            continue;
        }
        // @font-face { font-family: face; src: url("fonts/foo.ttf"); }
        // url is a path relative to the document container (e.g. an EPUB-embedded font).
        if (!fontMan->RegisterDocumentFont(getDocIndex(), _container, item->getUrl(), item->getFace(), item->getWeight(), item->getWidth(), item->getItalic(), item->getDocFragmentIdx())) {
            //CRLog::error("Failed to register document font face: %s file: %s", item->getFace().c_str(), LCSTR(item->getUrl()));
        }
    }
}

/// Registers a font declared by a parsed @font-face CSS rule (called as a
/// side-effect of CSS parsing, never from registerEmbeddedFonts()'s cache
/// re-open path) and records it in _fontList for cache serialisation.
/// The _fontList append only happens on successful registration, so that a
/// duplicate @font-face rule (e.g. repeated inline <style> across spine
/// items) is a cheap no-op rather than corrupting the serialised list.
/// Registering here, immediately as each rule is parsed, is what lets a
/// DocFragment's @font-face rules take effect before that same DocFragment's
/// body is styled (parseStyleSheet runs right before body styling, per
/// DocFragment). Without this, fonts would only become known to fontMan in a
/// separate batch after all DocFragments were processed, so early fragments
/// would style against an incomplete font registry and fall back to the
/// default font -- the same bug class the old pre/post-scan + forceReinitStyles()
/// design in epubfmt.cpp existed to paper over.
bool ldomDocument::registerFontFace(lString32 url, lString8 face, int weight, int width, bool italic, bool isLocal)
{
    if (url.empty() || face.empty())
        return false;
    int docFragIdx = _parsingDocFragmentIdx;
    bool registered;
    if (isLocal) {
        // src: local() resolves to a system font alias. The resolved target
        // (an installed system font) is always the same regardless of scope,
        // but the alias *mapping* itself is fragment-scoped: two DocFragments
        // may map the same family name to different local() targets, so
        // docFragIdx is passed through rather than registering document-wide.
        registered = fontMan->RegisterDocumentFontAlias(getDocIndex(), face, UnicodeToLocal(url), docFragIdx);
    }
    else if (url.startsWithNoCase(lString32("res://")) || url.startsWithNoCase(lString32("file://"))) {
        registered = fontMan->RegisterExternalFont(getDocIndex(), url, face, weight, width, italic, docFragIdx);
    }
    else {
        registered = fontMan->RegisterDocumentFont(getDocIndex(), _container, url, face, weight, width, italic, docFragIdx);
    }
    if (registered) {
        _fontList.add(url, face, weight, width, italic, isLocal, docFragIdx);
        // A node styled earlier in this same fresh parse may have already
        // resolved (and cached in _fontMap, keyed by style index) a fallback
        // font for a style referencing this family before it was registered.
        // Drop the whole map so any such stale resolution is redone against
        // the now-updated font registry -- see FONTFACE_PARSER_REFACTOR.md,
        // "Bug found via runtime verification: stale font-resolution cache".
        _fontMap.clear();
    }
    return registered;
}

/// returns object image stream
LVStreamRef ldomDocument::getObjectImageStream( lString32 refName )
{
    LVStreamRef ref;
    if ( refName.startsWith(lString32(BLOB_NAME_PREFIX)) ) {
        return _blobCache.getBlob(refName);
    }
    if ( refName.length() > 10 && refName[4] == ':' && refName.substr(0, 11).startsWithNoCase(lString32("data:image/")) ) {
        // <img src="data:image/png;base64,iVBORw0KG...>
        lString32 data = refName.substr(0, 50);
        int pos = data.pos(U";base64,");
        if ( pos > 0 ) {
            lString8 b64data = UnicodeToUtf8(refName.substr(pos+8));
            ref = LVStreamRef(new LVBase64Stream(b64data));
            return ref;
        }
        // <img src="data:image/svg+xml,%3Csvg width...>
        // <img src="data:image/svg+xml;utf8,<svg...>
        if ( data.startsWithNoCase(lString32("data:image/svg+xml")) ) {
            int pos = data.pos(U',');
            if ( pos > 0 ) {
                // The payload may or may not be percent-encoded (eg. a CSS
                // background-image - DecodeHTMLUrlString() is a no-op when
                // there is nothing to decode.
                lString8 plaindata = UnicodeToUtf8(DecodeHTMLUrlString(refName.substr(pos+1)));
                ref = LVCreateStringStream(plaindata);
                return ref;
            }
        }
    }
    if ( refName[0]!='#' ) {
        if ( !getContainer().isNull() ) {
            lString32 name = refName;
            if ( !getCodeBase().empty() )
                name = getCodeBase() + refName;
            ref = getContainer()->OpenStream(name.c_str(), LVOM_READ);
            if ( ref.isNull() ) {
                lString32 fname = getProps()->getStringDef( DOC_PROP_FILE_NAME, "" );
                fname = LVExtractFilenameWithoutExtension(fname);
                if ( !fname.empty() ) {
                    lString32 fn = fname + "_img";
//                    if ( getContainer()->GetObjectInfo(fn) ) {

//                    }
                    lString32 name = fn + "/" + refName;
                    if ( !getCodeBase().empty() )
                        name = getCodeBase() + name;
                    ref = getContainer()->OpenStream(name.c_str(), LVOM_READ);
                }
            }
            if ( ref.isNull() )
                CRLog::error("Cannot open stream by name %s", LCSTR(name));
        }
        return ref;
    }
    lUInt32 refValueId = findAttrValueIndex( refName.c_str() + 1 );
    if ( refValueId == (lUInt32)-1 ) {
        return ref;
    }
    ldomNode * objnode = getNodeById( refValueId );
    if ( !objnode || !objnode->isElement())
        return ref;
    ref = objnode->createBase64Stream();
    return ref;
}

/// returns object image source
LVImageSourceRef ldomDocument::getObjectImageSource( lString32 refName, ldomNode * node, bool assume_valid )
{
    LVStreamRef stream = getObjectImageStream( refName );
    if (stream.isNull())
         return LVImageSourceRef();
    return LVCreateStreamImageSource( stream, this, node, assume_valid );
}

void ldomDocument::resetNodeNumberingProps()
{
    lists.clear();
}

ListNumberingPropsRef ldomDocument::getNodeNumberingProps( lUInt32 nodeDataIndex )
{
    return lists.get(nodeDataIndex);
}

void ldomDocument::setNodeNumberingProps( lUInt32 nodeDataIndex, ListNumberingPropsRef v )
{
    lists.set(nodeDataIndex, v);
}

/// returns the sum of the decorations (margin, border, padding) enclosing this node in document flow
/// (provide account_height_below_strut_baseline=true for images, as they align on the baseline,
/// so their container would be larger because of the strut)
int ldomNode::getSurroundingAddedHeight(bool account_height_below_strut_baseline)
{
    int h = 0;
    ldomNode * n = this;
    // Reserve an ancestor's top/bottom decorations only while this node is
    // still at that edge in the block flow. Body padding should constrain
    // an image that is the body's only block content, but not one between
    // other blocks.
    bool has_top_edge = true;
    bool has_bottom_edge = true;
    while (true) {
        ldomNode * parent = n->getParentNode();
        lvdom_element_render_method rm = n->getRendMethod();
        if ( rm != erm_inline && rm != erm_invisible && rm != erm_killed) {
            // Margins and padding in % are scaled according to parent's width.
            int base_width = 0;
            if ( parent && !(parent->isNull()) ) {
                RenderRectAccessor fmt( parent );
                base_width = fmt.getWidth();
            }
            css_style_ref_t style = n->getStyle();
            if ( has_top_edge ) {
                h += lengthToPx( n, style->margin[2], base_width );
                h += lengthToPx( n, style->padding[2], base_width );
                h += measureBorder(n, 0);
            }
            if ( has_bottom_edge ) {
                h += lengthToPx( n, style->margin[3], base_width );
                h += lengthToPx( n, style->padding[3], base_width );
                h += measureBorder(n, 2);
            }
            if ( account_height_below_strut_baseline && rm == erm_final ) {
                if ( n == this && isImage() ) {
                    // We're usually called on an image by lvtextfm.cpp, where lvrend.cpp,
                    // for erm_final images, provides a strut of (0,0): so, ignore
                    // any computation from the font associated to this image.
                }
                else {
                    // Get line height as in renderFinalBlock()
                    int em = n->getFont()->getSize();
                    int fh = n->getFont()->getHeight();
                    int fb = n->getFont()->getBaseline();
                    int line_h;
                    if (gRenderDPI) {
                        if ( style->line_height.type == css_val_unspecified &&
                                    style->line_height.value == css_generic_normal ) {
                            line_h = fh; // line-height: normal
                        }
                        else {
                            line_h = lengthToPx(n, style->line_height, em, em, true);
                        }
                    }
                    else { // legacy (former code used font height for everything)
                        switch( style->line_height.type ) {
                            case css_val_percent:
                            case css_val_em:
                                line_h = lengthToPx(n, style->line_height, fh, fh);
                                break;
                            default: // Use font height (as line_h=16 in former code)
                                line_h = fh;
                                break;
                        }
                    }
                    if (line_h < 0) { // shouldn't happen
                        line_h = n->getFont()->getHeight(); // line-height: normal
                    }
                    int interline_scale_factor = getDocument()->getInterlineScaleFactor();
                    if ( style->line_height.type != css_val_screen_px && interline_scale_factor != INTERLINE_SCALE_FACTOR_NO_SCALE ) {
                        line_h = (line_h * interline_scale_factor) >> INTERLINE_SCALE_FACTOR_SHIFT;
                    }
                    int f_half_leading = (line_h - fh) / 2;
                    int baseline_to_bottom = line_h - fb - f_half_leading;
                    // Account the height below the strut baseline (but not
                    // if negative, ie. when a small line-height has pushed
                    // the baseline below the line box)
                    if ( baseline_to_bottom > 0 ) {
                        h += baseline_to_bottom;
                    }
                }
            }
        }
        if ( !parent || parent->isNull() )
            break;
        // Look for direct block-like siblings on either side. Text/inline,
        // hidden/killed nodes and floatBoxes do not move normal-flow content.
        for ( int side = 0; side < 2; side++ ) {
            bool top = side == 0;
            int idx = n->getNodeIndex() + (top ? -1 : 1);
            while ( idx >= 0 && idx < parent->getChildCount() ) {
                ldomNode * sibling = parent->getChildNode(idx);
                lvdom_element_render_method rm = sibling->getRendMethod(); // returns erm_invisible for text nodes
                if ( rm != erm_inline && rm != erm_invisible && rm != erm_killed && !sibling->isFloatingBox() )
                    break; // There is a sibling in the block axis: this is not an edge
                idx += top ? -1 : 1;
            }
            if ( idx >= 0 && idx < parent->getChildCount() ) {
                if ( top )
                    has_top_edge = false;
                else
                    has_bottom_edge = false;
            }
        }
        n = parent;
    }
    return h;
}

/// formats final block
// 'fmt' is the rect of the block node, and MUST have its width set
// (as ::renderFinalBlock( this, f.get(), fmt...) needs it to compute text-indent in %
// 'int width' is the available width for the inner content, and so
// caller must exclude block node padding from it.
int ldomNode::renderFinalBlock(  LFormattedTextRef & frmtext, RenderRectAccessor * fmt, int width, BlockFloatFootprint * float_footprint )
{
    ASSERT_NODE_NOT_NULL;
    if ( !isElement() )
        return 0;
    //CRLog::trace("renderFinalBlock()");
    CVRendBlockCache & cache = getDocument()->getRendBlockCache();
    LFormattedTextRef f;
    lvdom_element_render_method rm = getRendMethod();

    if ( cache.get( this, f ) ) {
        if ( f->isReusable() ) {
            frmtext = f;
            if ( rm != erm_final )
                return 0;
            //RenderRectAccessor fmt( this );
            //CRLog::trace("Found existing formatted object for node #%08X", (lUInt32)this);
            return fmt->getHeight();
        }
        // Not resuable: remove it, just to be sure it's properly freed
        cache.remove( this );
    }
    f = getDocument()->createFormattedText();
    if ( rm != erm_final )
        return 0;

    /// Render whole node content as single formatted object

    // Get some properties cached in this node's RenderRectAccessor
    // and set the initial flags and lang_cfg (for/from the final node
    // itself) for renderFinalBlock(),
    int direction = RENDER_RECT_PTR_GET_DIRECTION(fmt);
    lUInt32 flags = styleToTextFmtFlags( true, getStyle(), 0, direction );
    int lang_node_idx = fmt->getLangNodeIndex();
    TextLangCfg * lang_cfg = TextLangMan::getTextLangCfg(lang_node_idx>0 ? getDocument()->getTinyNode(lang_node_idx) : NULL);

    // Add this node's inner content (text and children nodes) as source text
    // and image fragments into the empty LFormattedText object
    ::renderFinalBlock( this, f.get(), fmt, flags, 0, -1, lang_cfg );
    // We need to store this LFormattedTextRef in the cache for it to
    // survive when leaving this function (some callers do use it).
    cache.set( this, f );

    // Gather some outer properties and context, so we can format (render)
    // the inner content in that context.
    // This page_h we provide to f->Format() is only used to enforce a max height to images
    int page_h = getDocument()->getPageHeight();
    // Save or restore outer floats footprint (it is only provided
    // when rendering the document - when this is called to draw the
    // node, or search for text and links, we need to get it from
    // the cached RenderRectAccessor).
    BlockFloatFootprint restored_float_footprint; // (need to be available when we exit the else {})
    if (float_footprint) { // Save it in this node's RenderRectAccessor
        float_footprint->store( this );
    }
    else { // Restore it from this node's RenderRectAccessor
        float_footprint = &restored_float_footprint;
        float_footprint->restore( this, (lUInt16)width );
    }
    if ( !getDocument()->isRendered() ) {
        // Full rendering in progress: avoid some uneeded work that
        // is only needed when we'll be drawing the formatted text
        // (like alignLign()): this will mark it as not reusable, and
        // one that is on a page to be drawn will be reformatted .
        f->requestLightFormatting();
    }
    int usable_left_overflow = fmt->getUsableLeftOverflow();
    int usable_right_overflow = fmt->getUsableRightOverflow();

    // Note: some properties are set into LFormattedText by lvrend.cpp's renderFinalBlock(),
    // while some others are only passed below as parameters to LFormattedText->Format().
    // The former should logically be source inner content properties (strut, text indent)
    // while the latter should be formatting and outer context properties (block width,
    // page height...).
    // There might be a few drifts from that logic, or duplicates ('direction' is
    // passed both ways), that could need a little rework.

    // Format/render inner content: this makes lines and words, which are
    // cached into the LFormattedText and ready to be used for drawing
    // and text selection.
    int h = f->Format((lUInt16)width, (lUInt16)page_h, direction, usable_left_overflow, usable_right_overflow,
                            getDocument()->getHangingPunctiationEnabled(), float_footprint);
    frmtext = f;
    //CRLog::trace("Created new formatted object for node #%08X", (lUInt32)this);
    return h;
}

/// formats final block again after change, returns true if size of block is changed
/// (not used anywhere, not updated to use RENDER_RECT_HAS_FLAG(fmt, INNER_FIELDS_SET)
bool ldomNode::refreshFinalBlock()
{
    ASSERT_NODE_NOT_NULL;
    if ( getRendMethod() != erm_final )
        return false;
    // TODO: implement reformatting of one node
    CVRendBlockCache & cache = getDocument()->getRendBlockCache();
    cache.remove( this );
    RenderRectAccessor fmt( this );
    lvRect oldRect, newRect;
    fmt.getRect( oldRect );
    LFormattedTextRef txtform;
    int width = fmt.getWidth();
    renderFinalBlock( txtform, &fmt, width-measureBorder(this,1)-measureBorder(this,3)
         -lengthToPx(this, this->getStyle()->padding[0],fmt.getWidth())
         -lengthToPx(this, this->getStyle()->padding[1],fmt.getWidth()) );
    fmt.getRect( newRect );
    if ( oldRect == newRect )
        return false;
    // TODO: relocate other blocks
    return true;
}

#endif

/// replace node with r/o persistent implementation
ldomNode * ldomNode::persist()
{
    ASSERT_NODE_NOT_NULL;
#if BUILD_LITE!=1
    if ( !isPersistent() ) {
        if ( isElement() ) {
            // ELEM->PELEM
            tinyElement * elem = NPELEM;
            int attrCount = elem->_attrs.length();
            int childCount = elem->_children.length();
            _handle._dataIndex = (_handle._dataIndex & ~0xF) | NT_PELEMENT;
            _data._pelem_addr = getDocument()->_elemStorage.allocElem(_handle._dataIndex, elem->_parentNode ? elem->_parentNode->_handle._dataIndex : 0, elem->_children.length(), elem->_attrs.length() );
            ElementDataStorageItem * data = getDocument()->_elemStorage.getElem(_data._pelem_addr);
            data->nsid = elem->_nsid;
            data->id = elem->_id;
            lUInt16 * attrs = data->attrs();
            int i;
            for ( i=0; i<attrCount; i++ ) {
                const lxmlAttribute * attr = elem->_attrs[i];
                attrs[i * 4] = attr->nsid;     // namespace
                attrs[i * 4 + 1] = attr->id;   // id
                attrs[i * 4 + 2] = (lUInt16)(attr->index & 0xFFFF);// value lower 2-bytes
                attrs[i * 4 + 3] = (lUInt16)(attr->index >> 16);// value higher 2-bytes
            }
            for ( i=0; i<childCount; i++ ) {
                data->children[i] = elem->_children[i];
            }
            data->rendMethod = (lUInt8)elem->_rendMethod;
            delete elem;
        } else {
            // TEXT->PTEXT
            lString8 utf8 = _data._text_ptr->getText();
            lUInt32 parentIndex = _data._text_ptr->getParentIndex();
            delete _data._text_ptr;
            _handle._dataIndex = (_handle._dataIndex & ~0xF) | NT_PTEXT;
            _data._ptext_addr = getDocument()->_textStorage.allocText(_handle._dataIndex, parentIndex, utf8 );
            // change type
        }
    }
#endif
    return this;
}

/// replace node with r/w implementation
ldomNode * ldomNode::modify()
{
    ASSERT_NODE_NOT_NULL;
#if BUILD_LITE!=1
    if ( isPersistent() ) {
        if ( isElement() ) {
            // PELEM->ELEM
            ElementDataStorageItem * data = getDocument()->_elemStorage.getElem(_data._pelem_addr);
            tinyElement * elem = new tinyElement(getDocument(), getParentNode(), data->nsid, data->id );
            for ( int i=0; i<data->childCount; i++ )
                elem->_children.add( data->children[i] );
            for ( int i=0; i<data->attrCount; i++ )
                elem->_attrs.add( data->attr(i) );
            _handle._dataIndex = (_handle._dataIndex & ~0xF) | NT_ELEMENT;
            elem->_rendMethod = (lvdom_element_render_method)data->rendMethod;
            getDocument()->_elemStorage.freeNode( _data._pelem_addr );
            NPELEM = elem;
        } else {
            // PTEXT->TEXT
            // convert persistent text to mutable
            lString8 utf8 = getDocument()->_textStorage.getText(_data._ptext_addr);
            lUInt32 parentIndex = getDocument()->_textStorage.getParent(_data._ptext_addr);
            getDocument()->_textStorage.freeNode( _data._ptext_addr );
            _data._text_ptr = new ldomTextNode( parentIndex, utf8 );
            // change type
            _handle._dataIndex = (_handle._dataIndex & ~0xF) | NT_TEXT;
        }
    }
#endif
    return this;
}


/// dumps memory usage statistics to debug log
void tinyNodeCollection::dumpStatistics()
{
    CRLog::info("*** Document memory usage: "
                "elements:%d, textNodes:%d, "
                "ptext=("
                "%d uncompressed), "
                "ptelems=("
                "%d uncompressed), "
                "rects=("
                "%d uncompressed), "
                "nodestyles=("
                "%d uncompressed), "
                "styles:%d, fonts:%d, renderedNodes:%d, "
                "totalNodes:%d(%dKb), mutableElements:%d(~%dKb)",
                _elemCount, _textCount,
                _textStorage.getUncompressedSize(),
                _elemStorage.getUncompressedSize(),
                _rectStorage.getUncompressedSize(),
                _styleStorage.getUncompressedSize(),
                _styles.length(), _fonts.length(),
#if BUILD_LITE!=1
                ((ldomDocument*)this)->_renderedBlockCache.length(),
#else
                0,
#endif
                _itemCount, _itemCount*16/1024,
                _tinyElementCount, _tinyElementCount*(sizeof(tinyElement)+8*4)/1024 );
}
lString32 tinyNodeCollection::getStatistics()
{
    lString32 s;
    s << "Elements: " << fmt::decimal(_elemCount) << ", " << fmt::decimal(_elemStorage.getUncompressedSize()/1024) << " KB\n";
    s << "Text nodes: " << fmt::decimal(_textCount) << ", " << fmt::decimal(_textStorage.getUncompressedSize()/1024) << " KB\n";
    s << "Styles: " << fmt::decimal(_styles.length()) << ", " << fmt::decimal(_styleStorage.getUncompressedSize()/1024) << " KB\n";
    s << "Font instances: " << fmt::decimal(_fonts.length()) << "\n";
    s << "Rects: " << fmt::decimal(_rectStorage.getUncompressedSize()/1024) << " KB\n";
    #if BUILD_LITE!=1
    s << "Cached rendered blocks: " << fmt::decimal(((ldomDocument*)this)->_renderedBlockCache.length()) << "\n";
    #endif
    s << "Total nodes: " << fmt::decimal(_itemCount) << ", " << fmt::decimal(_itemCount*16/1024) << " KB\n";
    s << "Mutable elements: " << fmt::decimal(_tinyElementCount) << ", " << fmt::decimal(_tinyElementCount*(sizeof(tinyElement)+8*4)/1024) << " KB";
    return s;
}


/// returns position pointer
ldomXPointer LVTocItem::getXPointer()
{
    if ( _position.isNull() && !_path.empty() ) {
        _position = _doc->createXPointer( _path );
        if ( _position.isNull() ) {
            CRLog::trace("TOC node is not found for path %s", LCSTR(_path) );
        } else {
            CRLog::trace("TOC node is found for path %s", LCSTR(_path) );
            // CRLog::trace("           gives xpointer: %s", UnicodeToLocal(_position.toString()).c_str());
        }
    }
    return _position;
}

/// returns position path
lString32 LVTocItem::getPath()
{
    if ( _path.empty() && !_position.isNull())
        _path = _position.toString();
    return _path;
}

/// returns Y position
int LVTocItem::getY()
{
#if BUILD_LITE!=1
    return getXPointer().toPoint().y;
#else
    return 0;
#endif
}

/// serialize to byte array (pointer will be incremented by number of bytes written)
bool LVTocItem::serialize( SerialBuf & buf )
{
//    LVTocItem *     _parent;
//    int             _level;
//    int             _index;
//    int             _page;
//    int             _percent;
//    lString32       _name;
//    ldomXPointer    _position;
//    LVPtrVector<LVTocItem> _children;

    buf << (lUInt32)_level << (lUInt32)_index << (lUInt32)_page << (lUInt32)_percent << (lUInt32)_children.length() << _name << getPath();
    if ( buf.error() )
        return false;
    for ( int i=0; i<_children.length(); i++ ) {
        _children[i]->serialize( buf );
        if ( buf.error() )
            return false;
    }
    return !buf.error();
}

/// deserialize from byte array (pointer will be incremented by number of bytes read)
bool LVTocItem::deserialize( ldomDocument * doc, SerialBuf & buf )
{
    if ( buf.error() )
        return false;
    lInt32 childCount = 0;
    buf >> _level >> _index >> _page >> _percent >> childCount >> _name >> _path;
//    CRLog::trace("[%d] %05d  %s  %s", _level, _page, LCSTR(_name), LCSTR(_path));
    if ( buf.error() )
        return false;
//    if ( _level>0 ) {
//        _position = doc->createXPointer( _path );
//        if ( _position.isNull() ) {
//            CRLog::error("Cannot find TOC node by path %s", LCSTR(_path) );
//            buf.seterror();
//            return false;
//        }
//    }
    for ( int i=0; i<childCount; i++ ) {
        LVTocItem * item = new LVTocItem(doc);
        if ( !item->deserialize( doc, buf ) ) {
            delete item;
            return false;
        }
        item->_parent = this;
        _children.add( item );
        if ( buf.error() )
            return false;
    }
    return true;
}

/// returns page number
//int LVTocItem::getPageNum( LVRendPageList & pages )
//{
//    return getSectionPage( _position.getNode(), pages );
//}


static inline void makeTocFromCrHintsOrHeadings( ldomNode * node, bool ensure_cr_hints )
{
    int level;
    if ( ensure_cr_hints ) {
        css_style_ref_t style = node->getStyle();
        if ( STYLE_HAS_CR_HINT(style, TOC_IGNORE) )
            return; // requested to be ignored via style tweaks
        if ( STYLE_HAS_CR_HINT(style, TOC_LEVELS_MASK) ) {
            if      ( STYLE_HAS_CR_HINT(style, TOC_LEVEL1) ) level = 1;
            else if ( STYLE_HAS_CR_HINT(style, TOC_LEVEL2) ) level = 2;
            else if ( STYLE_HAS_CR_HINT(style, TOC_LEVEL3) ) level = 3;
            else if ( STYLE_HAS_CR_HINT(style, TOC_LEVEL4) ) level = 4;
            else if ( STYLE_HAS_CR_HINT(style, TOC_LEVEL5) ) level = 5;
            else if ( STYLE_HAS_CR_HINT(style, TOC_LEVEL6) ) level = 6;
            else level = 7; // should not be reached
        }
        else if ( node->getNodeId() >= el_h1 && node->getNodeId() <= el_h6 )
            // el_h1 .. el_h6 are consecutive and ordered in include/fb2def.h
            level = node->getNodeId() - el_h1 + 1;
        else
            return;
    }
    else {
        if ( node->getNodeId() >= el_h1 && node->getNodeId() <= el_h6 )
            // el_h1 .. el_h6 are consecutive and ordered in include/fb2def.h
            level = node->getNodeId() - el_h1 + 1;
        else
            return;
    }
    lString32 title = removeSoftHyphens( node->getText(' ') );
    ldomXPointer xp = ldomXPointer(node, 0);
    LVTocItem * root = node->getDocument()->getToc();
    LVTocItem * parent = root;
    // Find adequate parent, or create intermediates
    int plevel = 1;
    while (plevel < level) {
        int nbc = parent->getChildCount();
        if (nbc) { // use the latest child
            parent = parent->getChild(nbc-1);
        }
        else {
            // If we'd like to stick it to the last parent found, even if
            // of wrong level, just do: break;
            // But it is cleaner to create intermediate(s)
            parent = parent->addChild(U"", xp, lString32::empty_str);
        }
        plevel++;
    }
    parent->addChild(title, xp, lString32::empty_str);
}

static void makeTocFromHeadings( ldomNode * node )
{
    makeTocFromCrHintsOrHeadings( node, false );
}

static void makeTocFromCrHintsOrHeadings( ldomNode * node )
{
    makeTocFromCrHintsOrHeadings( node, true );
}

static void makeTocFromDocFragments( ldomNode * node )
{
    if ( node->getNodeId() != el_DocFragment )
        return;
    // No title, and only level 1 with DocFragments
    ldomXPointer xp = ldomXPointer(node, 0);
    LVTocItem * root = node->getDocument()->getToc();
    root->addChild(U"", xp, lString32::empty_str);
}

void ldomDocument::buildTocFromHeadings()
{
    m_toc.clear();
    getRootNode()->recurseElements(makeTocFromHeadings);
}

void ldomDocument::buildAlternativeToc()
{
    m_toc.clear();
    // Look first for style tweaks specified -cr-hint: toc-level1 ... toc-level6
    // and/or headings (H1...H6)
    getRootNode()->recurseElements(makeTocFromCrHintsOrHeadings);
    // If no heading or hints found, fall back to gathering DocFraments
    if ( !m_toc.getChildCount() )
        getRootNode()->recurseElements(makeTocFromDocFragments);
    // m_toc.setAlternativeTocFlag() uses the root toc item _page property
    // (never used for the root node) to store the fact this is an
    // alternatve TOC. This info can then be serialized to cache and
    // retrieved without any additional work or space overhead.
    m_toc.setAlternativeTocFlag();
    // cache file will have to be updated with the alt TOC
    setCacheFileStale(true);
    _toc_from_cache_valid = false; // to force update of page numbers
}

void ldomDocument::buildSyntheticPageMap( int chars_per_synthetic_page )
{
    m_pagemap._is_document_provided = false;
    if ( m_pagemap._chars_per_synthetic_page == chars_per_synthetic_page ) {
        return; // already done
    }
    m_pagemap.clear();
    m_pagemap.invalidatePageInfo();
    if ( chars_per_synthetic_page <= 0 ) {
        m_pagemap._chars_per_synthetic_page = 0;
        return;
    }
    printf("CRE: building synthetic page map (%d)\n", chars_per_synthetic_page);
    m_pagemap._chars_per_synthetic_page = chars_per_synthetic_page;
    int page_num = 0;
    int count = 0; // chars needed until new page
    // We loop thru all text nodes, whether visible or not (as visiblity can be changed
    // with styles, and we want this to be stable)
    // Use our usual non-recursive node walker code.
    ldomNode * n = getRootNode();
    if ( n && n->getChildCount() > 0 ) {
        int index = 0;
        n = n->getChildNode(index);
        while ( true ) {
            // Check the node only the first time we meet it (index == 0) and
            // not when we get back to it from a child to process next sibling
            if ( index == 0 ) {
                if ( n->isElement() ) {
                    // We want to skip text from elements which would by default be hidden (<style>, <script>,
                    // some FB2 elements...), mostly so that a huge <style> at top of document doesn't
                    // generate many synthetic pages that would end up all on the first screen page.
                    const css_elem_def_props_t * ntype = n->getElementTypePtr();
                    if ( ntype && ntype->display == css_d_none ) {
                        // Ignore all children, get back to parent and have it process our sibling
                        index = n->getNodeIndex() + 1;
                        n = n->getParentNode();
                        if ( !n )
                            break; // back to root node
                        continue;
                    }
                    lUInt16 id = n->getNodeId();
                    if (id == el_DocFragment ) {
                        // Start a new page number on any new DocFragment (each HTML file
                        // in an EPUB), as this is stable
                        count = chars_per_synthetic_page;
                        page_num++;
                        lString32 title;
                        title.appendDecimal(page_num);
                        m_pagemap.addPage(title, ldomXPointer(n, 0), lString32::empty_str);
                    }
                }
                else { // isText()
                    lString32 text = n->getText();
                    int len = text.length();
                    int offset = 0;
                    while (len > count) {
                        offset += count;
                        len -= count;
                        count = chars_per_synthetic_page;
                        page_num++;
                        lString32 title;
                        title.appendDecimal(page_num);
                        m_pagemap.addPage(title, ldomXPointer(n, offset), lString32::empty_str);
                    }
                    count -= len;
                }
            }
            // Process next child
            if ( index < n->getChildCount() ) {
                n = n->getChildNode(index);
                index = 0;
                continue;
            }
            // No more child, get back to parent and have it process our sibling
            index = n->getNodeIndex() + 1;
            n = n->getParentNode();
            if ( !n )
                break; // back to root node
        }
    }
    // cache file will have to be updated with the new page map
    setCacheFileStale(true);
}
/// returns position pointer
ldomXPointer LVPageMapItem::getXPointer()
{
    if ( _position.isNull() && !_path.empty() ) {
        _position = _doc->createXPointer( _path );
        if ( _position.isNull() ) {
            CRLog::trace("LVPageMapItem node is not found for path %s", LCSTR(_path) );
        } else {
            CRLog::trace("LVPageMapItem node is found for path %s", LCSTR(_path) );
        }
    }
    return _position;
}

/// returns position path
lString32 LVPageMapItem::getPath()
{
    if ( _path.empty() && !_position.isNull())
        _path = _position.toString();
    return _path;
}

/// returns Y position
int LVPageMapItem::getDocY(bool refresh)
{
#if BUILD_LITE!=1
    if ( _doc_y < 0 || refresh )
        _doc_y = getXPointer().toPoint().y;
    if ( _doc_y < 0 && !_position.isNull() ) {
        // We got a xpointer, that did not resolve to a point.
        // It may be because the node it points to is invisible,
        // which may happen with pagebreak spans (that may not
        // be empty, and were set to "display: none").
        ldomXPointerEx xp = _position;
        if ( !xp.isVisible() ) {
            if ( xp.nextVisibleText() ) {
                _doc_y = xp.toPoint().y;
            }
            else {
                xp = _position;
                if ( xp.prevVisibleText() ) {
                    _doc_y = xp.toPoint().y;
                }
            }
        }
    }
    return _doc_y;
#else
    return 0;
#endif
}

/// serialize to byte array (pointer will be incremented by number of bytes written)
bool LVPageMapItem::serialize( SerialBuf & buf )
{
    buf << (lUInt32)_index << (lUInt32)_page << (lUInt32)_doc_y << _label << getPath();
    return !buf.error();
}

/// deserialize from byte array (pointer will be incremented by number of bytes read)
bool LVPageMapItem::deserialize( ldomDocument * doc, SerialBuf & buf )
{
    if ( buf.error() )
        return false;
    buf >> _index >> _page >> _doc_y >> _label >> _path;
    return !buf.error();

}

/// order items by their resolved document Y position
void LVPageMap::sortByDocY()
{
    // _doc_y must have been resolved by LVDocView::updatePageMapInfo() before we're called.
    // Items sharing the same position are tie-broken on their _index, so they keep their
    // relative order (a page list may reference the same location twice, and unresolved
    // items are given the position of their predecessor).
    // We use an insertion sort: page lists are small (a few hundred items at most), and
    // they are usually already ordered or nearly so - which this handles in O(n) passes,
    // while needing no additional dependency (LVPtrVector::sort() uses qsort(), which
    // is not stable, and we don't want to pull in <algorithm> for std::stable_sort()).
    int nb = _children.length();
    for ( int i=1; i<nb; i++ ) {
        LVPageMapItem * item = _children[i];
        int j = i - 1;
        while ( j >= 0 ) {
            LVPageMapItem * prev = _children[j];
            bool prev_is_after = prev->_doc_y != item->_doc_y ? prev->_doc_y > item->_doc_y
                                                              : prev->_index > item->_index;
            if ( !prev_is_after )
                break;
            _children[j+1] = prev; // shift it right (don't use LVPtrVector::set(),
                                   // which would delete the item it overwrites)
            j--;
        }
        _children[j+1] = item;
    }
    // Keep _index in sync with the new order, so it still is the index of the item
    // in this page map (as set by addPage()), and still a valid tie-break above if
    // we are called again.
    for ( int i=0; i<nb; i++ )
        _children[i]->_index = i;
}

/// serialize to byte array (pointer will be incremented by number of bytes written)
bool LVPageMap::serialize( SerialBuf & buf )
{
    buf << (lUInt32)_valid_for_visible_page_numbers << (lUInt32)_chars_per_synthetic_page
        << (lUInt32)_is_document_provided << (lUInt32)_has_document_provided
        << (lUInt32)_children.length() << _source;
    if ( buf.error() )
        return false;
    for ( int i=0; i<_children.length(); i++ ) {
        _children[i]->serialize( buf );
        if ( buf.error() )
            return false;
    }
    return !buf.error();
}

/// deserialize from byte array (pointer will be incremented by number of bytes read)
bool LVPageMap::deserialize( ldomDocument * doc, SerialBuf & buf )
{
    if ( buf.error() )
        return false;
    lUInt32 validForVisiblePageNumbers = 0;
    lUInt32 charsPerSyntheticPage = 0;
    lUInt32 isDocumentProvided = 0;
    lUInt32 hasDocumentProvided = 0;
    lUInt32 childCount = 0;
    buf >> validForVisiblePageNumbers >> charsPerSyntheticPage >> isDocumentProvided >> hasDocumentProvided >> childCount >> _source;
    if ( buf.error() )
        return false;
    _valid_for_visible_page_numbers = (int)validForVisiblePageNumbers;
    _chars_per_synthetic_page = (int)charsPerSyntheticPage;
    _is_document_provided = (bool)isDocumentProvided;
    _has_document_provided = (bool)hasDocumentProvided;
    for ( lUInt32 i=0; i<childCount; i++ ) {
        LVPageMapItem * item = new LVPageMapItem(doc);
        if ( !item->deserialize( doc, buf ) ) {
            delete item;
            return false;
        }
        _children.add( item );
        if ( buf.error() )
            return false;
    }
    return true;
}


#if 0 && defined(_DEBUG)

#define TEST_FILE_NAME "/tmp/test-cache-file.dat"

#include <lvdocview.h>

void testCacheFile()
{
#if BUILD_LITE!=1
    CRLog::info("Starting CacheFile unit test");
    lUInt8 data1[] = {'T', 'e', 's', 't', 'd', 'a', 't', 'a', 1, 2, 3, 4, 5, 6, 7};
    lUInt8 data2[] = {'T', 'e', 's', 't', 'd', 'a', 't', 'a', '2', 1, 2, 3, 4, 5, 6, 7};
    lUInt8 * buf1;
    lUInt8 * buf2;
    int sz1;
    int sz2;
    lString32 fn(TEST_FILE_NAME);

    {
        lUInt8 data1[] = {'T', 'e', 's', 't', 'D', 'a', 't', 'a', '1'};
        lUInt8 data2[] = {'T', 'e', 's', 't', 'D', 'a', 't', 'a', '2', 1, 2, 3, 4, 5, 6, 7};
        LVStreamRef s = LVOpenFileStream( fn.c_str(), LVOM_APPEND );
        s->SetPos(0);
        s->Write(data1, sizeof(data1), NULL);
        s->SetPos(4096);
        s->Write(data1, sizeof(data1), NULL);
        s->SetPos(8192);
        s->Write(data2, sizeof(data2), NULL);
        s->SetPos(4096);
        s->Write(data2, sizeof(data2), NULL);
        lUInt8 buf[16];
        s->SetPos(0);
        s->Read(buf, sizeof(data1), NULL);
        MYASSERT(!memcmp(buf, data1, sizeof(data1)), "read 1 content");
        s->SetPos(4096);
        s->Read(buf, sizeof(data2), NULL);
        MYASSERT(!memcmp(buf, data2, sizeof(data2)), "read 2 content");

        //return;
    }

    // write
    {
        CacheFile f;
        MYASSERT(f.open(cs32("/tmp/blabla-not-exits-file-name"))==false, "Wrong failed open result");
        MYASSERT(f.create( fn )==true, "new file created");
        MYASSERT(f.write(CBT_TEXT_DATA, 1, data1, sizeof(data1), true)==true, "write 1");
        MYASSERT(f.write(CBT_ELEM_DATA, 3, data2, sizeof(data2), false)==true, "write 2");

        MYASSERT(f.read(CBT_TEXT_DATA, 1, buf1, sz1)==true, "read 1");
        MYASSERT(f.read(CBT_ELEM_DATA, 3, buf2, sz2)==true, "read 2");
        MYASSERT(sz1==sizeof(data1), "read 1 size");
        MYASSERT(!memcmp(buf1, data1, sizeof(data1)), "read 1 content");
        MYASSERT(sz2==sizeof(data2), "read 2 size");
        MYASSERT(!memcmp(buf2, data2, sizeof(data2)), "read 2 content");
    }
    // write
    {
        CacheFile f;
        MYASSERT(f.open(fn)==true, "Wrong failed open result");
        MYASSERT(f.read(CBT_TEXT_DATA, 1, buf1, sz1)==true, "read 1");
        MYASSERT(f.read(CBT_ELEM_DATA, 3, buf2, sz2)==true, "read 2");
        MYASSERT(sz1==sizeof(data1), "read 1 size");
        MYASSERT(!memcmp(buf1, data1, sizeof(data1)), "read 1 content");
        MYASSERT(sz2==sizeof(data2), "read 2 size");
        MYASSERT(!memcmp(buf2, data2, sizeof(data2)), "read 2 content");
    }

    CRLog::info("Finished CacheFile unit test");
#endif
}

#ifdef _WIN32
#define TEST_FN_TO_OPEN "/projects/test/bibl.fb2.zip"
#else
#define TEST_FN_TO_OPEN "/home/lve/src/test/bibl.fb2.zip"
#endif

void runFileCacheTest()
{
#if BUILD_LITE!=1
    CRLog::info("====Cache test started =====");

    // init and clear cache
    ldomDocCache::init(cs32("/tmp/cr3cache"), 100);
    MYASSERT(ldomDocCache::enabled(), "clear cache");

    {
        CRLog::info("====Open document and save to cache=====");
        LVDocView view(4);
        view.Resize(600, 800);
        bool res = view.LoadDocument(TEST_FN_TO_OPEN);
        MYASSERT(res, "load document");
        view.getPageImage(0);
        view.getDocProps()->setInt(PROP_FORCED_MIN_FILE_SIZE_TO_CACHE, 30000);
        view.swapToCache();
        //MYASSERT(res, "swap to cache");
        view.getDocument()->dumpStatistics();
    }
    {
        CRLog::info("====Open document from cache=====");
        LVDocView view(4);
        view.Resize(600, 800);
        bool res = view.LoadDocument(TEST_FN_TO_OPEN);
        MYASSERT(res, "load document");
        view.getDocument()->dumpStatistics();
        view.getPageImage(0);
    }
    CRLog::info("====Cache test finished=====");
#endif
}

void runBasicTinyDomUnitTests()
{
    CRLog::info("==========================");
    CRLog::info("Starting tinyDOM unit test");
    ldomDocument * doc = new ldomDocument();
    ldomNode * root = doc->getRootNode();//doc->allocTinyElement( NULL, 0, 0 );
    MYASSERT(root!=NULL,"root != NULL");

    int el_p = doc->getElementNameIndex(U"p");
    int el_title = doc->getElementNameIndex(U"title");
    int el_strong = doc->getElementNameIndex(U"strong");
    int el_emphasis = doc->getElementNameIndex(U"emphasis");
    int attr_id = doc->getAttrNameIndex(U"id");
    int attr_name = doc->getAttrNameIndex(U"name");
    static lUInt16 path1[] = {el_title, el_p, 0};
    static lUInt16 path2[] = {el_title, el_p, el_strong, 0};

    CRLog::info("* simple DOM operations, tinyElement");
    MYASSERT(root->isRoot(),"root isRoot");
    MYASSERT(root->getParentNode()==NULL,"root parent is null");
    MYASSERT(root->getParentIndex()==0,"root parent index == 0");
    MYASSERT(root->getChildCount()==0,"empty root child count");
    ldomNode * el1 = root->insertChildElement(el_p);
    MYASSERT(root->getChildCount()==1,"root child count 1");
    MYASSERT(el1->getParentNode()==root,"element parent node");
    MYASSERT(el1->getParentIndex()==root->getDataIndex(),"element parent node index");
    MYASSERT(el1->getNodeId()==el_p, "node id");
    MYASSERT(el1->getNodeNsId()==LXML_NS_NONE, "node nsid");
    MYASSERT(!el1->isRoot(),"elem not isRoot");
    ldomNode * el2 = root->insertChildElement(el_title);
    MYASSERT(root->getChildCount()==2,"root child count 2");
    MYASSERT(el2->getNodeId()==el_title, "node id");
    MYASSERT(el2->getNodeNsId()==LXML_NS_NONE, "node nsid");
    lString32 nodename = el2->getNodeName();
    //CRLog::debug("node name: %s", LCSTR(nodename));
    MYASSERT(nodename==U"title","node name");
    ldomNode * el21 = el2->insertChildElement(el_p);
    MYASSERT(root->getNodeLevel()==1,"node level 1");
    MYASSERT(el2->getNodeLevel()==2,"node level 2");
    MYASSERT(el21->getNodeLevel()==3,"node level 3");
    MYASSERT(el21->getNodeIndex()==0,"node index single");
    MYASSERT(el1->getNodeIndex()==0,"node index first");
    MYASSERT(el2->getNodeIndex()==1,"node index last");
    MYASSERT(root->getNodeIndex()==0,"node index for root");
    MYASSERT(root->getFirstChild()==el1,"first child");
    MYASSERT(root->getLastChild()==el2,"last child");
    MYASSERT(el2->getFirstChild()==el21,"first single child");
    MYASSERT(el2->getLastChild()==el21,"last single child");
    MYASSERT(el21->getFirstChild()==NULL,"first child - no children");
    MYASSERT(el21->getLastChild()==NULL,"last child - no children");
    ldomNode * el0 = root->insertChildElement(1, LXML_NS_NONE, el_title);
    MYASSERT(el1->getNodeIndex()==0,"insert in the middle");
    MYASSERT(el0->getNodeIndex()==1,"insert in the middle");
    MYASSERT(el2->getNodeIndex()==2,"insert in the middle");
    MYASSERT(root->getChildNode(0)==el1,"child node 0");
    MYASSERT(root->getChildNode(1)==el0,"child node 1");
    MYASSERT(root->getChildNode(2)==el2,"child node 2");
    ldomNode * removedNode = root->removeChild( 1 );
    MYASSERT(removedNode==el0,"removed node");
    el0->destroy();
    MYASSERT(el0->isNull(),"destroyed node isNull");
    MYASSERT(root->getChildNode(0)==el1,"child node 0, after removal");
    MYASSERT(root->getChildNode(1)==el2,"child node 1, after removal");
    ldomNode * el02 = root->insertChildElement(5, LXML_NS_NONE, el_emphasis);
    MYASSERT(el02==el0,"removed node reusage");

    {
        ldomNode * f1 = root->findChildElement(path1);
        MYASSERT(f1==el21, "find 1 on mutable - is el21");
        MYASSERT(f1->getNodeId()==el_p, "find 1 on mutable");
        //ldomNode * f2 = root->findChildElement(path2);
        //MYASSERT(f2!=NULL, "find 2 on mutable - not null");
        //MYASSERT(f2==el21, "find 2 on mutable - is el21");
        //MYASSERT(f2->getNodeId()==el_strong, "find 2 on mutable");
    }

    CRLog::info("* simple DOM operations, mutable text");
    lString32 sampleText("Some sample text.");
    lString32 sampleText2("Some sample text 2.");
    lString32 sampleText3("Some sample text 3.");
    ldomNode * text1 = el1->insertChildText(sampleText);
    MYASSERT(text1->getText()==sampleText, "sample text 1 match unicode");
    MYASSERT(text1->getNodeLevel()==3,"text node level");
    MYASSERT(text1->getNodeIndex()==0,"text node index");
    MYASSERT(text1->isText(),"text node isText");
    MYASSERT(!text1->isElement(),"text node isElement");
    MYASSERT(!text1->isNull(),"text node isNull");
    ldomNode * text2 = el1->insertChildText(0, sampleText2);
    MYASSERT(text2->getNodeIndex()==0,"text node index, insert at beginning");
    MYASSERT(text2->getText()==sampleText2, "sample text 2 match unicode");
    MYASSERT(text2->getText8()==UnicodeToUtf8(sampleText2), "sample text 2 match utf8");
    text1->setText(sampleText2);
    MYASSERT(text1->getText()==sampleText2, "sample text 1 match unicode, changed");
    text1->setText8(UnicodeToUtf8(sampleText3));
    MYASSERT(text1->getText()==sampleText3, "sample text 1 match unicode, changed 8");
    MYASSERT(text1->getText8()==UnicodeToUtf8(sampleText3), "sample text 1 match utf8, changed");

    MYASSERT(el1->getFirstTextChild()==text2, "firstTextNode");
    MYASSERT(el1->getLastTextChild()==text1, "lastTextNode");
    MYASSERT(el21->getLastTextChild()==NULL, "lastTextNode NULL");

#if BUILD_LITE!=1
    CRLog::info("* style cache");
    {
        css_style_ref_t style1;
        style1 = css_style_ref_t( new css_style_rec_t );
        style1->display = css_d_block;
        style1->white_space = css_ws_normal;
        style1->text_align = css_ta_left;
        style1->text_align_last = css_ta_left;
        style1->text_decoration = css_td_none;
        style1->text_transform = css_tt_none;
        style1->hyphenate = css_hyph_auto;
        style1->color.type = css_val_unspecified;
        style1->color.value = 0x000000;
        style1->background_color.type = css_val_unspecified;
        style1->background_color.value = 0xFFFFFF;
        style1->page_break_before = css_pb_auto;
        style1->page_break_after = css_pb_auto;
        style1->page_break_inside = css_pb_auto;
        style1->vertical_align.type = css_val_unspecified;
        style1->vertical_align.value = css_va_baseline;
        style1->font_family = css_ff_sans_serif;
        style1->font_size.type = css_val_px;
        style1->font_size.value = 24 << 8;
        style1->font_name = cs8("Arial");
        style1->font_weight = 400;
        style1->font_style = css_fs_normal;
        style1->font_features.type = css_val_unspecified;
        style1->font_features.value = 0;
        style1->text_indent.type = css_val_px;
        style1->text_indent.value = 0;
        style1->line_height.type = css_val_unspecified;
        style1->line_height.value = css_generic_normal; // line-height: normal
        style1->cr_hint.type = css_val_unspecified;
        style1->cr_hint.value = CSS_CR_HINT_NONE;

        css_style_ref_t style2;
        style2 = css_style_ref_t( new css_style_rec_t );
        style2->display = css_d_block;
        style2->white_space = css_ws_normal;
        style2->text_align = css_ta_left;
        style2->text_align_last = css_ta_left;
        style2->text_decoration = css_td_none;
        style2->text_transform = css_tt_none;
        style2->hyphenate = css_hyph_auto;
        style2->color.type = css_val_unspecified;
        style2->color.value = 0x000000;
        style2->background_color.type = css_val_unspecified;
        style2->background_color.value = 0xFFFFFF;
        style2->page_break_before = css_pb_auto;
        style2->page_break_after = css_pb_auto;
        style2->page_break_inside = css_pb_auto;
        style2->vertical_align.type = css_val_unspecified;
        style2->vertical_align.value = css_va_baseline;
        style2->font_family = css_ff_sans_serif;
        style2->font_size.type = css_val_px;
        style2->font_size.value = 24 << 8;
        style2->font_name = cs8("Arial");
        style2->font_weight = 400;
        style2->font_style = css_fs_normal;
        style2->font_features.type = css_val_unspecified;
        style2->font_features.value = 0;
        style2->text_indent.type = css_val_px;
        style2->text_indent.value = 0;
        style2->line_height.type = css_val_unspecified;
        style2->line_height.value = css_generic_normal; // line-height: normal
        style2->cr_hint.type = css_val_unspecified;
        style2->cr_hint.value = CSS_CR_HINT_NONE;

        css_style_ref_t style3;
        style3 = css_style_ref_t( new css_style_rec_t );
        style3->display = css_d_block;
        style3->white_space = css_ws_normal;
        style3->text_align = css_ta_right;
        style3->text_align_last = css_ta_left;
        style3->text_decoration = css_td_none;
        style3->text_transform = css_tt_none;
        style3->hyphenate = css_hyph_auto;
        style3->color.type = css_val_unspecified;
        style3->color.value = 0x000000;
        style3->background_color.type = css_val_unspecified;
        style3->background_color.value = 0xFFFFFF;
        style3->page_break_before = css_pb_auto;
        style3->page_break_after = css_pb_auto;
        style3->page_break_inside = css_pb_auto;
        style3->vertical_align.type = css_val_unspecified;
        style3->vertical_align.value = css_va_baseline;
        style3->font_family = css_ff_sans_serif;
        style3->font_size.type = css_val_px;
        style3->font_size.value = 24 << 8;
        style3->font_name = cs8("Arial");
        style3->font_weight = 400;
        style3->font_style = css_fs_normal;
        style3->font_features.type = css_val_unspecified;
        style3->font_features.value = 0;
        style3->text_indent.type = css_val_px;
        style3->text_indent.value = 0;
        style3->line_height.type = css_val_unspecified;
        style3->line_height.value = css_generic_normal; // line-height: normal
        style3->cr_hint.type = css_val_unspecified;
        style3->cr_hint.value = CSS_CR_HINT_NONE;

        el1->setStyle(style1);
        css_style_ref_t s1 = el1->getStyle();
        MYASSERT(!s1.isNull(), "style is set");
        el2->setStyle(style2);
        MYASSERT(*style1==*style2, "identical styles : == is true");
        MYASSERT(calcHash(*style1)==calcHash(*style2), "identical styles have the same hashes");
        MYASSERT(el1->getStyle().get()==el2->getStyle().get(), "identical styles reused");
        el21->setStyle(style3);
        MYASSERT(el1->getStyle().get()!=el21->getStyle().get(), "different styles not reused");
    }

    CRLog::info("* font cache");
    {
        font_ref_t font1 = fontMan->GetFont(24, 400, false, css_ff_sans_serif, cs8("DejaVu Sans"));
        font_ref_t font2 = fontMan->GetFont(24, 400, false, css_ff_sans_serif, cs8("DejaVu Sans"));
        font_ref_t font3 = fontMan->GetFont(28, 800, false, css_ff_serif, cs8("DejaVu Sans Condensed"));
        MYASSERT(el1->getFont().isNull(), "font is not set");
        el1->setFont(font1);
        MYASSERT(!el1->getFont().isNull(), "font is set");
        el2->setFont(font2);
        MYASSERT(*font1==*font2, "identical fonts : == is true");
        MYASSERT(calcHash(font1)==calcHash(font2), "identical styles have the same hashes");
        MYASSERT(el1->getFont().get()==el2->getFont().get(), "identical fonts reused");
        el21->setFont(font3);
        MYASSERT(el1->getFont().get()!=el21->getFont().get(), "different fonts not reused");
    }

    CRLog::info("* persistance test");

    el2->setAttributeValue(LXML_NS_NONE, attr_id, U"id1");
    el2->setAttributeValue(LXML_NS_NONE, attr_name, U"name1");
    MYASSERT(el2->getNodeId()==el_title, "mutable node id");
    MYASSERT(el2->getNodeNsId()==LXML_NS_NONE, "mutable node nsid");
    MYASSERT(el2->getAttributeValue(attr_id)==U"id1", "attr id1 mutable");
    MYASSERT(el2->getAttributeValue(attr_name)==U"name1", "attr name1 mutable");
    MYASSERT(el2->getAttrCount()==2, "attr count mutable");
    el2->persist();
    MYASSERT(el2->getAttributeValue(attr_id)==U"id1", "attr id1 pers");
    MYASSERT(el2->getAttributeValue(attr_name)==U"name1", "attr name1 pers");
    MYASSERT(el2->getNodeId()==el_title, "persistent node id");
    MYASSERT(el2->getNodeNsId()==LXML_NS_NONE, "persistent node nsid");
    MYASSERT(el2->getAttrCount()==2, "attr count persist");

    {
        ldomNode * f1 = root->findChildElement(path1);
        MYASSERT(f1==el21, "find 1 on mutable - is el21");
        MYASSERT(f1->getNodeId()==el_p, "find 1 on mutable");
    }

    el2->modify();
    MYASSERT(el2->getNodeId()==el_title, "mutable 2 node id");
    MYASSERT(el2->getNodeNsId()==LXML_NS_NONE, "mutable 2 node nsid");
    MYASSERT(el2->getAttributeValue(attr_id)==U"id1", "attr id1 mutable 2");
    MYASSERT(el2->getAttributeValue(attr_name)==U"name1", "attr name1 mutable 2");
    MYASSERT(el2->getAttrCount()==2, "attr count mutable 2");

    {
        ldomNode * f1 = root->findChildElement(path1);
        MYASSERT(f1==el21, "find 1 on mutable - is el21");
        MYASSERT(f1->getNodeId()==el_p, "find 1 on mutable");
    }

    CRLog::info("* convert to persistent");
    CRTimerUtil infinite;
    doc->persist(infinite);
    doc->dumpStatistics();

    MYASSERT(el21->getFirstChild()==NULL,"first child - no children");
    MYASSERT(el21->isPersistent(), "persistent before insertChildElement");
    ldomNode * el211 = el21->insertChildElement(el_strong);
    MYASSERT(!el21->isPersistent(), "mutable after insertChildElement");
    el211->persist();
    MYASSERT(el211->isPersistent(), "persistent before insertChildText");
    el211->insertChildText(cs32(U"bla bla bla"));
    el211->insertChildText(cs32(U"bla bla blaw"));
    MYASSERT(!el211->isPersistent(), "modifable after insertChildText");
    //el21->insertChildElement(el_strong);
    MYASSERT(el211->getChildCount()==2, "child count, in mutable");
    el211->persist();
    MYASSERT(el211->getChildCount()==2, "child count, in persistent");
    el211->modify();
    MYASSERT(el211->getChildCount()==2, "child count, in mutable again");
    CRTimerUtil infinite2;
    doc->persist(infinite2);

    ldomNode * f1 = root->findChildElement(path1);
    MYASSERT(f1->getNodeId()==el_p, "find 1");
    ldomNode * f2 = root->findChildElement(path2);
    MYASSERT(f2->getNodeId()==el_strong, "find 2");
    MYASSERT(f2 == el211, "find 2, ref");


    CRLog::info("* compacting");
    doc->compact();
    doc->dumpStatistics();
#endif

    delete doc;


    CRLog::info("Finished tinyDOM unit test");

    CRLog::info("==========================");

}

void runCHMUnitTest()
{
#if CHM_SUPPORT_ENABLED==1
#if BUILD_LITE!=1
    LVStreamRef stream = LVOpenFileStream("/home/lve/src/test/mysql.chm", LVOM_READ);
    MYASSERT ( !stream.isNull(), "container stream opened" );
    CRLog::trace("runCHMUnitTest() -- file stream opened ok");
    LVContainerRef dir = LVOpenCHMContainer( stream );
    MYASSERT ( !dir.isNull(), "container opened" );
    CRLog::trace("runCHMUnitTest() -- container opened ok");
    LVStreamRef s = dir->OpenStream(U"/index.html", LVOM_READ);
    MYASSERT ( !s.isNull(), "item opened" );
    CRLog::trace("runCHMUnitTest() -- index.html opened ok: size=%d", (int)s->GetSize());
    lvsize_t bytesRead = 0;
    char buf[1000];
    MYASSERT( s->SetPos(100)==100, "SetPos()" );
    MYASSERT( s->Read(buf, 1000, &bytesRead)==LVERR_OK, "Read()" );
    MYASSERT( bytesRead==1000, "Read() -- bytesRead" );
    buf[999] = 0;
    CRLog::trace("CHM/index.html Contents 1000: %s", buf);

    MYASSERT( s->SetPos(0)==0, "SetPos() 2" );
    MYASSERT( s->Read(buf, 1000, &bytesRead)==LVERR_OK, "Read() 2" );
    MYASSERT( bytesRead==1000, "Read() -- bytesRead 2" );
    buf[999] = 0;
    CRLog::trace("CHM/index.html Contents 0: %s", buf);
#endif
#endif
}

static void makeTestFile( const char * fname, int size )
{
    LVStreamRef s = LVOpenFileStream( fname, LVOM_WRITE );
    MYASSERT( !s.isNull(), "makeTestFile create" );
    int seed = 0;
    lUInt8 * buf = new lUInt8[size];
    for ( int i=0; i<size; i++ ) {
        buf[i] = (seed >> 9) & 255;
        seed = seed * 31 + 14323;
    }
    MYASSERT( s->Write(buf, size, NULL)==LVERR_OK, "makeTestFile write" );
    delete[] buf;
}

void runBlockWriteCacheTest()
{



    int sz = 2000000;
    const char * fn1 = "/tmp/tf1.dat";
    const char * fn2 = "/tmp/tf2.dat";
    //makeTestFile( fn1, sz );
    //makeTestFile( fn2, sz );

    CRLog::debug("BlockCache test started");

    LVStreamRef s1 = LVOpenFileStream( fn1, LVOM_APPEND );
    LVStreamRef s2 =  LVCreateBlockWriteStream( LVOpenFileStream( fn2, LVOM_APPEND ), 0x8000, 16);
    MYASSERT(! s1.isNull(), "s1");
    MYASSERT(! s2.isNull(), "s2");
    LVStreamRef ss = LVCreateCompareTestStream(s1, s2);
    lUInt8 buf[0x100000];
    for ( int i=0; i<sizeof(buf); i++ ) {
        buf[i] = (lUInt8)(rand() & 0xFF);
    }
    //memset( buf, 0xAD, 1000000 );
    ss->SetPos( 0 );
    ss->Write( buf, 150, NULL );
    ss->SetPos( 0 );
    ss->Write( buf, 150, NULL );
    ss->SetPos( 0 );
    ss->Write( buf, 150, NULL );


    ss->SetPos( 1000 );
    ss->Read( buf, 5000, NULL );
    ss->SetPos( 100000 );
    ss->Read( buf+10000, 150000, NULL );

    ss->SetPos( 1000 );
    ss->Write( buf, 15000, NULL );
    ss->SetPos( 1000 );
    ss->Read( buf+100000, 15000, NULL );
    ss->Read( buf, 1000000, NULL );


    ss->SetPos( 1000 );
    ss->Write( buf, 15000, NULL );
    ss->Write( buf, 15000, NULL );
    ss->Write( buf, 15000, NULL );
    ss->Write( buf, 15000, NULL );


    ss->SetPos( 100000 );
    ss->Write( buf+15000, 150000, NULL );
    ss->SetPos( 100000 );
    ss->Read( buf+25000, 200000, NULL );

    ss->SetPos( 100000 );
    ss->Read( buf+55000, 200000, NULL );

    ss->SetPos( 100000 );
    ss->Write( buf+1000, 250000, NULL );
    ss->SetPos( 150000 );
    ss->Read( buf, 50000, NULL );
    ss->SetPos( 1000000 );
    ss->Write( buf, 500000, NULL );
    for ( int i=0; i<10; i++ )
        ss->Write( buf, 5000, NULL );
    ss->Read( buf, 50000, NULL );

    ss->SetPos( 5000000 );
    ss->Write( buf, 500000, NULL );
    ss->SetPos( 4800000 );
    ss->Read( buf, 500000, NULL );

    for ( int i=0; i<20; i++ ) {
        int op = (rand() & 15) < 5;
        long offset = (rand()&0x7FFFF);
        long foffset = (rand()&0x3FFFFF);
        long size = (rand()&0x3FFFF);
        ss->SetPos(foffset);
        if ( op==0 ) {
            // read
            ss->Read(buf+offset, size, NULL);
        } else {
            ss->Write(buf+offset, size, NULL);
        }
    }

    CRLog::debug("BlockCache test finished");

}

void runTinyDomUnitTests()
{
    CRLog::info("runTinyDomUnitTests()");
    runBlockWriteCacheTest();

    runBasicTinyDomUnitTests();

    CRLog::info("==========================");
    testCacheFile();

    runFileCacheTest();
    CRLog::info("==========================");

}

#endif
