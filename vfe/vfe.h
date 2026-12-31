//******************************************************************************
///
/// @file vfe/vfe.h
///
/// @todo   What's in here?
///
/// @author Christopher J. Cason
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2018 Persistence of Vision Raytracer Pty. Ltd.
///
/// POV-Ray is free software: you can redistribute it and/or modify
/// it under the terms of the GNU Affero General Public License as
/// published by the Free Software Foundation, either version 3 of the
/// License, or (at your option) any later version.
///
/// POV-Ray is distributed in the hope that it will be useful,
/// but WITHOUT ANY WARRANTY; without even the implied warranty of
/// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
/// GNU Affero General Public License for more details.
///
/// You should have received a copy of the GNU Affero General Public License
/// along with this program.  If not, see <http://www.gnu.org/licenses/>.
///
/// ----------------------------------------------------------------------------
///
/// POV-Ray is based on the popular DKB raytracer version 2.12.
/// DKBTrace was originally written by David K. Buck.
/// DKBTrace Ver 2.0-2.12 were written by David K. Buck & Aaron A. Collins.
///
/// @endparblock
///
//******************************************************************************

#ifndef POVRAY_VFE_VFE_H
#define POVRAY_VFE_VFE_H

#include <cassert>
#include <cstdint>
#include <memory>
#include <string>

#include <boost/format.hpp>
#include <boost/bind.hpp>
#include <boost/function.hpp>

#include "povms/povmscpp.h"
#include "povms/povmsid.h"

#include "base/platformbase.h"
#include "base/timer.h"

#include "frontend/console.h"
#include "frontend/display.h"
#include "frontend/filemessagehandler.h"
#include "frontend/imagemessagehandler.h"
#include "frontend/parsermessagehandler.h"
#include "frontend/processrenderoptions.h"
#include "frontend/rendermessagehandler.h"
#include "frontend/renderfrontend.h"

#include "syspovconfigfrontend.h"
#include "vfeplatform.h"
#include "vfepovms.h"
#include "vfesession.h"

namespace vfe
{
  using namespace pov_frontend;

  class vfeException : public runtime_error
  {
    public:
      vfeException() : runtime_error("") {}
      vfeException(const string str) : runtime_error(str) {}
      virtual ~vfeException() throw() {}
  } ;

  class vfeCriticalError : public vfeException
  {
    public:
      vfeCriticalError() : m_Line(0), vfeException() {}
      vfeCriticalError(const string str) : m_Line(0), vfeException(str) {}
      vfeCriticalError(const string str, const string filename, int line) :
        vfeException(str), m_Filename(filename), m_Line(line) {}
      virtual ~vfeCriticalError() throw() {}

      const string Filename() { return m_Filename; }
      int Line() { return m_Line; }

      const string m_Filename;
      const int m_Line;
  };

  class vfeInvalidDataError : public vfeCriticalError
  {
    public:
      vfeInvalidDataError(const string str) : vfeCriticalError(str) {}
      virtual ~vfeInvalidDataError() throw() {}
  };

  class vfeConsole : public Console
  {
    public:
      vfeConsole(vfeSession *session, int width = -1);
      virtual ~vfeConsole();

      virtual void Initialise();
      virtual void Output(const string&);
      virtual void Output(const string&, vfeSession::MessageType mType);
      virtual void Output(const char *str, vfeSession::MessageType mType = vfeSession::mUnclassified);
      virtual void BufferOutput(const char *str, unsigned int chars = 0, vfeSession::MessageType mType = vfeSession::mUnclassified);

    protected:
      char buffer [8192];
      char rawBuffer [16384] ;

      vfeSession* m_Session;
  };

  class vfePlatformBase : public PlatformBase
  {
    public:
      vfePlatformBase();
      vfePlatformBase(vfeSession& session);
      virtual ~vfePlatformBase();

      virtual UCS2String GetTemporaryPath(void);
      virtual UCS2String CreateTemporaryFile(void);
      virtual void DeleteTemporaryFile(const UCS2String& filename);
      virtual bool ReadFileFromURL(OStream *file, const UCS2String& url, const UCS2String& referrer = UCS2String());
      virtual FILE* OpenLocalFile (const UCS2String& name, const char *mode);
      virtual void DeleteLocalFile (const UCS2String& name);
      virtual bool AllowLocalFileAccess (const UCS2String& name, const unsigned int fileType, bool write);
      virtual bool ListLocalDirectory (const UCS2String& dir, vector<UCS2String>& names);

    protected:
      vfeSession* m_Session;
  };

  class vfeParserMessageHandler : public ParserMessageHandler
  {
    public:
      vfeParserMessageHandler();
      virtual ~vfeParserMessageHandler();

    protected:
      virtual void Options(Console *, POVMS_Object&, bool);
      virtual void Statistics(Console *, POVMS_Object&, bool);
      virtual void Progress(Console *, POVMS_Object&, bool);
      virtual void Warning(Console *, POVMS_Object&, bool);
      virtual void Error(Console *, POVMS_Object&, bool);
      virtual void FatalError(Console *, POVMS_Object&, bool);
      virtual void DebugInfo(Console *, POVMS_Object&, bool);
      virtual const std::vector<std::string> *GetSettingsFiles() const;

      vfeSession* m_Session;
  };

  class vfeRenderMessageHandler : public RenderMessageHandler
  {
    public:
      vfeRenderMessageHandler();
      virtual ~vfeRenderMessageHandler();

    protected:
      virtual void Options(Console *, POVMS_Object&, bool);
      virtual void Statistics(Console *, POVMS_Object&, bool);
      virtual void Progress(Console *, POVMS_Object&, bool);
      virtual void Warning(Console *, POVMS_Object&, bool);
      virtual void Error(Console *, POVMS_Object&, bool);
      virtual void FatalError(Console *, POVMS_Object&, bool);

      vfeSession *m_Session;
  };

  class vfeProcessRenderOptions : public ProcessRenderOptions
  {
    public:
      vfeProcessRenderOptions(vfeSession *);
      virtual ~vfeProcessRenderOptions();

    protected:
      virtual int ReadSpecialOptionHandler(INI_Parser_Table *, char *, POVMSObjectPtr);
      virtual int ReadSpecialSwitchHandler(Cmd_Parser_Table *, char *, POVMSObjectPtr, bool);
      virtual int WriteSpecialOptionHandler(INI_Parser_Table *, POVMSObjectPtr, OTextStream *);
      virtual int ProcessUnknownString(char *, POVMSObjectPtr);
      virtual ITextStream *OpenFileForRead(const char *, POVMSObjectPtr);
      virtual ITextStream *OpenSettingsFile(const char *);
      virtual bool GetHomeFolder(const std::string& user, std::string& folder) const;
      virtual bool GetOwnVariable(const std::string& name, std::string& value) const;
      virtual OTextStream *OpenFileForWrite(const char *, POVMSObjectPtr);
      virtual void ParseError (const char *, ...);
      virtual void ParseErrorAt (ITextStream *, const char *, ...);
      virtual void WriteError (const char *, ...);
      virtual void ParseWarning (const char *, ...);
      virtual void ParseWarningAt (ITextStream *, const char *, ...);

    protected:
      vfeSession* m_Session;
  };

  /// Memory-mapped file shared with other processes.
  ///
  /// This class maps the beginning of a file into memory for read/write access,
  /// such that changes become visible to any other process mapping or reading
  /// the same file.
  ///
  /// @note
  ///     The implementation is platform specific, in `vfe/unix/vfeplatform.cpp`
  ///     and `vfe/win/vfeplatform.cpp`. On a Unix system without `<sys/mman.h>`
  ///     @ref Open() always fails with an explanatory error text.
  ///
  class MappedFile final
  {
    public:

      MappedFile();
      MappedFile(const MappedFile&) = delete;
      MappedFile& operator=(const MappedFile&) = delete;
      ~MappedFile();

      /// Create or open a file and map its first `size` bytes for read/write access.
      ///
      /// The file is created if it does not exist, and grown to `size` bytes if it
      /// is shorter. A longer file is not shortened, since another process may
      /// still have it mapped. The content is not changed (except that bytes added
      /// by growing the file read as zero). Any mapping held by this object is
      /// closed first.
      ///
      /// @param  fileName    Name of the file.
      /// @param  size        Number of bytes to map; must be non-zero.
      /// @return             `true` on success. On failure the object is closed and
      ///                     @ref GetErrorText() describes the reason.
      ///
      bool Open(const UCS2String& fileName, std::uint_least64_t size);

      /// Unmap and close the file. The file itself is kept.
      void Close();

      /// Start of the mapped data, or `nullptr` if no file is mapped.
      void* GetData() const;

      /// Size of the mapped data in bytes, or 0 if no file is mapped.
      std::size_t GetSize() const;

      /// Description of the reason the last call to @ref Open() failed.
      const std::string& GetErrorText() const;

    private:

      struct Data;
      std::unique_ptr<Data> mpData;
  };

  /// Header of the shared display buffer.
  ///
  /// The `+SM<file>` option (INI `Shared_Memory_File=<file>`) makes the render
  /// preview display write its pixels to a memory-mapped file as well, so that
  /// another process can show the image while it is being rendered. With the
  /// display off (`-D`), POV-Ray creates a plain `vfeDisplay` that shows nothing
  /// and only writes the file (see `VirtualFrontEnd::CreateDisplay()`), so the
  /// buffer can be had without a preview window. The option was contributed by Leonardo Zide for LeoCAD (GitHub pull request #344);
  /// LeoCAD's reader is `qt/lc_renderdialog.cpp` in its repository, and the
  /// layout below is the one it reads.
  ///
  /// @par Layout
  /// The file starts with this 20-byte header: five unsigned 32-bit integers in
  /// the byte order of the machine that renders (little-endian on every platform
  /// POV-Ray currently ships for), without padding. The pixels follow at byte
  /// offset 20: `Width * Height` pixels of 4 bytes each, red, green, blue and
  /// alpha in that order (8 bits each, encoded with the display gamma, alpha not
  /// premultiplied), row by row from the top row down, each row from left to
  /// right, with no padding between rows. Pixels not rendered yet are 0 (transparent
  /// black). The file is at least `20 + Width * Height * 4` bytes long and may be
  /// longer: POV-Ray grows it as needed but never shortens it, since a reader may
  /// still have it mapped.
  ///
  /// @par Life cycle
  /// The file is created (or opened, if it exists) when the display of a frame is
  /// created, after the scene has been parsed. For every frame of an animation the
  /// header is rewritten: `Version` is set to 0, `Width`, `Height`,
  /// `PixelsWritten` and `PixelsRead` are set, the pixels are cleared, and then
  /// `Version` is set to 1. During the render each pixel is stored before
  /// `PixelsWritten` is advanced past it. POV-Ray unmaps the file when the render
  /// ends, keeps it, and never deletes it: the reader deletes it when done.
  ///
  /// @par Reading
  /// A reader maps the file (or re-reads it) and treats the header as valid only
  /// while `Version` is 1. A change of `Width` or `Height`, or `PixelsWritten`
  /// going back to a value lower than the last one seen, means a new frame has
  /// started. `PixelsWritten` differing from the last value seen means there are
  /// new pixels. `PixelsRead` is for the reader: POV-Ray resets it to 0 at the
  /// start of each frame and never reads it; LeoCAD stores the `PixelsWritten`
  /// value it has displayed there and takes `PixelsRead == 0` to mean "new
  /// image". If the image size can change between frames, a reader that maps the
  /// file must re-map it when `Width` or `Height` change.
  ///
  struct vfeDisplayBufferHeader final
  {
    std::uint32_t Version;        ///< Layout version: 1, or 0 while the header is being rewritten.
    std::uint32_t Width;          ///< Image width in pixels.
    std::uint32_t Height;         ///< Image height in pixels.
    /// Number of rendered pixels stored in the current frame so far, modulo 2^32.
    /// Preview blocks (the mosaic preview, `+SP`, and the radiosity pretrace) are
    /// written to the buffer but not counted, so without `+SP` the value reaches
    /// `Width * Height` exactly when the frame is complete. With `+SP` it ends
    /// lower, since pixels already shown in their final colour by the last
    /// preview pass are not stored again.
    std::uint32_t PixelsWritten;
    std::uint32_t PixelsRead;     ///< Reserved for the reader; set to 0 at the start of each frame.
  };

  class vfeDisplay : public Display
  {
    public:
      vfeDisplay(unsigned int width, unsigned int height, vfeSession *session, bool visible = false);
      virtual ~vfeDisplay();

      virtual void Initialise();
      virtual void Close();
      virtual void Show();
      virtual void Hide();
      virtual void DrawPixel(unsigned int x, unsigned int y, const RGBA8& colour);
      virtual void DrawRectangleFrame(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour);
      virtual void DrawFilledRectangle(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour);
      virtual void DrawPixelBlock(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8 *colour);
      virtual void Clear();

      /// Whether this display is writing a shared display buffer (`+SM`).
      bool HasSharedBuffer() const { return m_SharedBuffer != nullptr; }

      /// The mapped shared display buffer: the header, followed by `GetWidth() * GetHeight()`
      /// pixels (see @ref vfeDisplayBufferHeader); `nullptr` if none is mapped. Valid until
      /// the buffer is unmapped (see @ref SharedBufferUnmapping()).
      const vfeDisplayBufferHeader *GetSharedBuffer() const;

      /// Unmap the shared display buffer, if any, after calling @ref SharedBufferUnmapping().
      /// The file and its content are kept. Does nothing if no buffer is mapped, so it may be
      /// called more than once.
      void CloseSharedBuffer();

      /// Called once for each mapping of the shared display buffer (`+SM`), just before it is
      /// unmapped; the default does nothing. A derived display that reads the buffer from other
      /// threads overrides this to stop doing so, or to take what it still needs.
      ///
      /// @par When
      /// Whenever a mapping made by @ref InitialiseSharedBuffer() is released: when a render
      /// ends in any way (finished, stopped, failed, or after an exception), at the end of each
      /// frame of an animation, when @ref InitialiseSharedBuffer() maps the buffer again, and
      /// when the session's front end is destroyed with a render still open. It is not called
      /// when no buffer was mapped: without `+SM`, or when mapping failed.
      ///
      /// @par Thread
      /// The thread that calls @ref CloseSharedBuffer(): for every case above, the VFE worker
      /// thread (the one that runs `vfeSession::WorkerThread()` and creates and initialises the
      /// display). The display must not wait for its user interface thread here, since that
      /// thread may itself be waiting for the session; it must not throw either.
      ///
      /// @par Buffer
      /// The buffer (see @ref GetSharedBuffer()) is still mapped and valid during the call,
      /// and VFE writes no more pixels to it from then on; it is unmapped as soon as the call returns,
      /// so no thread may touch it after that.
      ///
      /// @par Destruction
      /// A base-class destructor cannot call a derived override, so the destructor of this
      /// class unmaps a buffer still mapped without calling this. VFE closes the buffer before
      /// it lets go of the display, but a derived display that may be destroyed some other way
      /// with the buffer still mapped (for instance if its own @ref Initialise() throws after
      /// mapping the buffer) calls @ref CloseSharedBuffer() at the start of its own destructor,
      /// or before it throws.
      virtual void SharedBufferUnmapping();

    protected:
      /// Map the shared display buffer if the `+SM` option names a file, and
      /// reset its header and pixels; do nothing otherwise.
      /// Derived displays that override @ref Initialise() call this to support
      /// `+SM`, and the `SharedBuffer*` methods below from their drawing methods.
      /// @throws pov_base::Exception if the file cannot be created or mapped.
      void InitialiseSharedBuffer();
      void SharedBufferDrawPixel(unsigned int x, unsigned int y, const RGBA8& colour);
      void SharedBufferDrawPixelBlock(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8 *colour);
      void SharedBufferDrawFilledRectangle(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour);
      void SharedBufferClear();

      vfeSession *m_Session;
      std::vector<RGBA8> m_Pixels;
      bool m_VisibleOnCreation;

    private:
      std::unique_ptr<MappedFile> m_SharedBuffer;
      std::uint32_t m_SharedPixelsWritten;

      void SharedBufferAdvance(std::uint_least64_t count);
  };

  class VirtualFrontEnd
  {
    public:
      VirtualFrontEnd(vfeSession& session, POVMSContext ctx, POVMSAddress addr, POVMS_Object& msg, POVMS_Object *result, shared_ptr<Console>& console) ;
      virtual ~VirtualFrontEnd() ;

      virtual bool Start(POVMS_Object& opts) ;
      virtual bool Stop() ;
      virtual bool Pause() ;
      virtual bool Resume() ;
      virtual State Process() ;
      virtual State GetState() const { return state; }
      virtual void SetResultPointers(Console **cr, Image **ir, Display **dr) ;
      virtual bool IsPausable() ;
      virtual bool Paused() ;
      virtual bool PausePending() { return m_PauseRequested; }
      virtual shared_ptr<Display> GetDisplay() { return renderFrontend.GetDisplay(viewId); }

      // TODO: take care of any pending messages (e.g. a thread waiting on a blocking send)
      virtual void InvalidateBackend() { backendAddress = POVMSInvalidAddress; }

      // to be called before the messages that are still in the queue are handled for the last time
      virtual void TakeNoMoreFrames() { renderFrontend.TakeNoMoreFrames(viewId); }

    protected:
      virtual Console *CreateConsole()
        { return new vfeConsole(m_Session, m_Session->GetConsoleWidth()); }
      virtual Display *CreateDisplay(unsigned int width, unsigned int height);
      bool HandleShelloutCancel();
      void CheckSharedDisplayBuffer();
      void CloseSharedDisplayBuffer();

      RenderFrontend<vfeParserMessageHandler,FileMessageHandler,vfeRenderMessageHandler,ImageMessageHandler> renderFrontend;
      POVMSAddress backendAddress;
      State state;
      POVMS_Object options;
      RenderFrontendBase::SceneId sceneId;
      RenderFrontendBase::ViewId viewId;
      shared_ptr<AnimationProcessing> animationProcessing ;
      shared_ptr<ImageProcessing> imageProcessing ;
      shared_ptr<ShelloutProcessing> shelloutProcessing;
      Console **consoleResult;
      Display **displayResult;
      vfeSession* m_Session;
      vfePlatformBase m_PlatformBase;
      bool m_PausedAfterFrame;
      bool m_PauseRequested;
      bool m_SharedBufferWarned;
      State m_PostPauseState;
  };
}

#endif // POVRAY_VFE_VFE_H
