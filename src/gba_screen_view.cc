
#include "gba_screen_view.h"
#include "gba_ppu.h"

namespace
{
    CFbsBitmap* gFrameBitmap = NULL;
    TUint32* gColorLut = NULL;
    const TInt KScaledWidth = 640;
    const TInt KScaledHeight = 426;

    // Peta koordinat sumber dihitung sekali saat inisialisasi.
    // Ini mempertahankan skala bitmap 640x426 (2,67x) tanpa
    // pembagian/perkalian koordinat pada setiap piksel setiap frame.
    TUint8 gScaleX[KScaledWidth];
    TUint8 gScaleY[KScaledHeight];
    TUint16 gScaleXStart[KGbaScreenWidth];
    TUint16 gScaleXEnd[KGbaScreenWidth];
    TUint32 gScaledRow[KScaledWidth];

    // Profiling redraw terpisah dari emulasi CPU/PPU.
    TUint32 gConvertPerfTicks = 0;
    TUint32 gBlitPerfTicks = 0;
    TUint32 gDrawCount = 0;

    TBool gOwnsFbsSession = EFalse;
    TInt gInitError = KErrNotReady;

    TBuf<64> gStatus;
    TBuf<64> gStatus2;

    // Posisi teks status (dihitung ulang oleh BuildControls).
    TInt gStatusX = 6;
    TInt gStatusY1 = 0;
    TInt gStatusY2 = 0;

    // Tinggi minimum area kontrol agar tombol layar ditampilkan.
    const TInt KMinControlsHeight = 110;

    // Tinggi yang dicadangkan untuk tombol saat layar game dihitung.
    const TInt KReservedControls = 150;

    struct TControl
    {
        TInt x0;
        TInt y0;
        TInt x1;
        TInt y1;
        TUint16 mask;
        TInt label;     // indeks label
    };

    const TInt KMaxControls = 24;

    // Label tombol (indeks dipakai TControl::label).
    enum
    {
        ELblNone = 0,
        ELblUp,
        ELblDown,
        ELblLeft,
        ELblRight,
        ELblA,
        ELblB,
        ELblL,
        ELblR,
        ELblStart,
        ELblSelect,
        ELblMenu,
        ELblAB
    };

    void AddControl(
        TControl* aList,
        TInt& aCount,
        TInt aX0,
        TInt aY0,
        TInt aX1,
        TInt aY1,
        TUint16 aMask,
        TInt aLabel
    )
    {
        TControl& c = aList[aCount++];
        c.x0 = aX0;
        c.y0 = aY0;
        c.x1 = aX1;
        c.y1 = aY1;
        c.mask = aMask;
        c.label = aLabel;
    }

    TInt MinI(TInt a, TInt b) { return a < b ? a : b; }
    TInt MaxI(TInt a, TInt b) { return a > b ? a : b; }

    TRect ComputeGameRect(const TSize& aSize)
    {
        TInt w = MinI(aSize.iWidth, (aSize.iHeight * 3) / 2);
        TInt h = (w * 160) / 240;
        if (h > aSize.iHeight) {
            h = aSize.iHeight;
            w = (h * 240) / 160;
        }
        const TInt x = (aSize.iWidth - w) / 2;
        const TInt y = (aSize.iHeight - h) / 2;
        return TRect(TPoint(x, y), TSize(w, h));
    }

    TInt BuildControls(const TSize& aSize, TControl* aOut)
    {
        const TRect game = ComputeGameRect(aSize);
        const TInt left = game.iTl.iX;
        const TInt top = game.iTl.iY;
        const TInt w = game.Width();
        const TInt h = game.Height();
        TInt n = 0;
        const TInt shoulderW = w / 7;
        const TInt shoulderH = MaxI(h / 12, 24);
        AddControl(aOut,n,left+8,top+6,left+8+shoulderW,top+6+shoulderH,KNgbaKeyL,ELblL);
        AddControl(aOut,n,left+w-8-shoulderW,top+6,left+w-8,top+6+shoulderH,KNgbaKeyR,ELblR);
        AddControl(aOut,n,left+w/2-shoulderW/2,top+6,left+w/2+shoulderW/2,top+6+shoulderH,KNgbaKeyMenu,ELblMenu);
        const TInt d = MaxI(MinI(h/7,w/10),28);
        const TInt padX = left+12;
        const TInt padY = top+h-3*d-12;
        for(TInt row=0;row<3;++row) for(TInt col=0;col<3;++col) {
            if(row==1 && col==1) continue;
            TUint16 mask=0; TInt label=ELblNone;
            if(row==0){mask|=KNgbaKeyUp;label=ELblUp;}
            if(row==2){mask|=KNgbaKeyDown;label=ELblDown;}
            if(col==0){mask|=KNgbaKeyLeft;label=ELblLeft;}
            if(col==2){mask|=KNgbaKeyRight;label=ELblRight;}
            if(row!=1 && col!=1) label=ELblNone;
            AddControl(aOut,n,padX+col*d,padY+row*d,padX+(col+1)*d,padY+(row+1)*d,mask,label);
        }
        const TInt btn=MaxI(MinI(d,w/9),32);
        const TInt bx=left+w-12-btn;
        const TInt by=top+h-2*btn-20;
        AddControl(aOut,n,bx,by,bx+btn,by+btn,KNgbaKeyA,ELblA);
        AddControl(aOut,n,bx-btn-10,by+btn/2,bx-10,by+btn+btn/2,KNgbaKeyB,ELblB);
        const TInt ssW=MaxI(w/9,48), ssH=MaxI(h/18,22);
        const TInt ssY=top+h-ssH-10;
        AddControl(aOut,n,left+w/2-ssW-6,ssY,left+w/2-6,ssY+ssH,KNgbaKeySelect,ELblSelect);
        AddControl(aOut,n,left+w/2+6,ssY,left+w/2+ssW+6,ssY+ssH,KNgbaKeyStart,ELblStart);
        gStatusX=left+shoulderW+20; gStatusY1=top+shoulderH+24; gStatusY2=gStatusY1+18;
        return n;
    }

    void DrawLabel(CWindowGc& aGc, const TControl& aCtl, const TDesC& aText)
    {
        aGc.SetPenColor(TRgb(0xFF, 0xFF, 0xFF));
        aGc.DrawText(
            aText,
            TRect(TPoint(aCtl.x0, aCtl.y0), TPoint(aCtl.x1, aCtl.y1)),
            (aCtl.y1 - aCtl.y0) / 2 + 6,
            CGraphicsContext::ECenter
        );
    }

    void DrawControls(
        CWindowGc& aGc,
        const TSize& aSize,
        CFont* aFont,
        TUint16 aPressed
    )
    {
        TControl controls[KMaxControls];
        const TInt count = BuildControls(aSize, controls);

        if (count == 0)
            return;

        _LIT(KUp, "^");
        _LIT(KDown, "v");
        _LIT(KLeft, "<");
        _LIT(KRight, ">");
        _LIT(KA, "A");
        _LIT(KB, "B");
        _LIT(KL, "L");
        _LIT(KR, "R");
        _LIT(KStart, "START");
        _LIT(KSelect, "SELECT");
        _LIT(KMenu, "MENU");
        _LIT(KAB, "AB");

        if (aFont != NULL)
            aGc.UseFont(aFont);

        aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
        aGc.SetPenStyle(CGraphicsContext::ESolidPen);

        for (TInt i = 0; i < count; ++i)
        {
            const TControl& c = controls[i];

            const TBool pressed =
                (c.mask != KNgbaKeyMenu) &&
                ((aPressed & c.mask) == c.mask);

            aGc.SetPenColor(pressed ? TRgb(0x30, 0x90, 0xFF) : TRgb(0xC0, 0xD0, 0xE8));

            aGc.DrawRect(
                TRect(TPoint(c.x0, c.y0), TPoint(c.x1, c.y1))
            );

            if (aFont == NULL)
                continue;

            switch (c.label)
            {
            case ELblUp:     DrawLabel(aGc, c, KUp); break;
            case ELblDown:   DrawLabel(aGc, c, KDown); break;
            case ELblLeft:   DrawLabel(aGc, c, KLeft); break;
            case ELblRight:  DrawLabel(aGc, c, KRight); break;
            case ELblA:      DrawLabel(aGc, c, KA); break;
            case ELblB:      DrawLabel(aGc, c, KB); break;
            case ELblL:      DrawLabel(aGc, c, KL); break;
            case ELblR:      DrawLabel(aGc, c, KR); break;
            case ELblStart:  DrawLabel(aGc, c, KStart); break;
            case ELblSelect: DrawLabel(aGc, c, KSelect); break;
            case ELblMenu:   DrawLabel(aGc, c, KMenu); break;
            case ELblAB:     DrawLabel(aGc, c, KAB); break;
            default: break;
            }
        }

        if (aFont != NULL)
            aGc.DiscardFont();
    }

    // Mengubah RGB555 menjadi XRGB8888 640x426 dengan hasil
    // nearest-neighbour yang sama. Konversi warna dilakukan per piksel
    // sumber, lalu piksel hasil diperluas secara horizontal dan vertikal.
    TBool ConvertFrame()
    {
        const TUint16* source = NgbaPpuGetFrameBufferRgb555();
        if (source == NULL || gFrameBitmap == NULL) return EFalse;

        gFrameBitmap->LockHeap();
        TUint8* base = reinterpret_cast<TUint8*>(gFrameBitmap->DataAddress());
        if (base == NULL) {
            gFrameBitmap->UnlockHeap();
            return EFalse;
        }

        const TInt stride = gFrameBitmap->DataStride();
        TInt previousSourceY = -1;

        for (TInt y = 0; y < KScaledHeight; ++y) {
            const TInt sourceY = gScaleY[y];

            // Buat ulang baris hanya saat baris sumber berubah.
            if (sourceY != previousSourceY) {
                const TUint16* src = source + sourceY * KGbaScreenWidth;

                for (TInt sx = 0; sx < KGbaScreenWidth; ++sx) {
                    const TUint32 color = gColorLut[src[sx] & 0x7FFFu];
                    const TInt start = gScaleXStart[sx];
                    const TInt end = gScaleXEnd[sx];

                    for (TInt dx = start; dx < end; ++dx)
                        gScaledRow[dx] = color;
                }
                previousSourceY = sourceY;
            }

            TUint32* dst =
                reinterpret_cast<TUint32*>(base + y * stride);
            Mem::Copy(dst, gScaledRow, KScaledWidth * sizeof(TUint32));
        }

        gFrameBitmap->UnlockHeap();
        return ETrue;
    }
}

// --------------------------------------------------
// INISIALISASI
// --------------------------------------------------

TInt NgbaScreenViewInitialize()
{
    if (gFrameBitmap != NULL)
        return KErrNone;

    // Aplikasi ini memakai RWsSession langsung (bukan framework CONE),
    // sehingga sesi Font & Bitmap Server HARUS disambungkan sendiri.
    // Tanpa ini CFbsBitmap::Create() gagal dan layar game tetap putih.
    if (RFbsSession::GetSession() == NULL)
    {
        const TInt connectError = RFbsSession::Connect();

        if (connectError != KErrNone)
        {
            gInitError = connectError;
            return connectError;
        }

        gOwnsFbsSession = ETrue;
    }

    // LUT dialokasikan dari heap agar tidak memperbesar segmen RW statis
    // yang dibatasi oleh toolchain Symbian.
    gColorLut = static_cast<TUint32*>(User::Alloc(32768 * sizeof(TUint32)));
    if (gColorLut == NULL) {
        gInitError = KErrNoMemory;
        return KErrNoMemory;
    }

    for (TInt i=0;i<32768;++i) {
        const TUint32 r=(i&31u), g=((i>>5)&31u), b=((i>>10)&31u);
        const TUint32 r8=(r<<3)|(r>>2), g8=(g<<3)|(g>>2), b8=(b<<3)|(b>>2);
        gColorLut[i]=0xFF000000u|(r8<<16)|(g8<<8)|b8;
    }

    // Precompute nearest-neighbour mapping untuk bitmap 640x426.
    // Rumus identik dengan pemetaan sebelumnya, jadi tidak mengubah
    // rasio, posisi, atau hasil scaling gambar.
    for (TInt x = 0; x < KScaledWidth; ++x) {
        gScaleX[x] = static_cast<TUint8>(
            (x * KGbaScreenWidth) / KScaledWidth
        );
    }
    // Batas rentang tujuan untuk setiap piksel sumber. Ini identik
    // dengan nearest-neighbour lama, tetapi LUT dibaca hanya 240 kali/baris.
    for (TInt x = 0; x < KGbaScreenWidth; ++x) {
        gScaleXStart[x] = static_cast<TUint16>(
            (x * KScaledWidth + KGbaScreenWidth - 1) / KGbaScreenWidth
        );
        gScaleXEnd[x] = static_cast<TUint16>(
            ((x + 1) * KScaledWidth + KGbaScreenWidth - 1) /
            KGbaScreenWidth
        );
    }
    for (TInt y = 0; y < KScaledHeight; ++y) {
        gScaleY[y] = static_cast<TUint8>(
            (y * KGbaScreenHeight) / KScaledHeight
        );
    }

    gFrameBitmap = new CFbsBitmap();

    if (gFrameBitmap == NULL)
    {
        User::Free(gColorLut);
        gColorLut = NULL;
        gInitError = KErrNoMemory;
        return KErrNoMemory;
    }

    const TInt error = gFrameBitmap->Create(
        TSize(KScaledWidth, KScaledHeight),
        EColor16MU
    );

    if (error != KErrNone)
    {
        delete gFrameBitmap;
        gFrameBitmap = NULL;
        User::Free(gColorLut);
        gColorLut = NULL;
        gInitError = error;
        return error;
    }

    gInitError = KErrNone;
    return KErrNone;
}

void NgbaScreenViewShutdown()
{
    delete gFrameBitmap;
    gFrameBitmap = NULL;
    User::Free(gColorLut);
    gColorLut = NULL;

    if (gOwnsFbsSession)
    {
        RFbsSession::Disconnect();
        gOwnsFbsSession = EFalse;
    }
}

TInt NgbaScreenViewError()
{
    return gInitError;
}

void NgbaScreenViewGetPerformanceTicks(
    TUint32& aConvertTicks,
    TUint32& aBlitTicks,
    TUint32& aDrawCount
)
{
    aConvertTicks = gConvertPerfTicks;
    aBlitTicks = gBlitPerfTicks;
    aDrawCount = gDrawCount;
    gConvertPerfTicks = 0;
    gBlitPerfTicks = 0;
    gDrawCount = 0;
}

void NgbaScreenViewSetStatus(const TDesC& aText)
{
    gStatus.Copy(aText.Left(gStatus.MaxLength()));
}

void NgbaScreenViewSetStatus2(const TDesC& aText)
{
    gStatus2.Copy(aText.Left(gStatus2.MaxLength()));
}

TRect NgbaScreenViewGameRect(const TSize& aSize)
{
    return ComputeGameRect(aSize);
}

TRect NgbaScreenViewControlsRect(const TSize& aSize)
{
    const TRect game = ComputeGameRect(aSize);

    return TRect(
        TPoint(0, game.iBr.iY),
        TPoint(aSize.iWidth, aSize.iHeight)
    );
}

TUint16 NgbaScreenViewHitTest(
    const TPoint& aPoint,
    const TSize& aSize
)
{
    TControl controls[KMaxControls];
    const TInt count = BuildControls(aSize, controls);

    for (TInt i = 0; i < count; ++i)
    {
        const TControl& c = controls[i];

        if (aPoint.iX >= c.x0 && aPoint.iX < c.x1 &&
            aPoint.iY >= c.y0 && aPoint.iY < c.y1)
        {
            return c.mask;
        }
    }

    return 0;
}

// --------------------------------------------------
// MENGGAMBAR
// --------------------------------------------------

void NgbaScreenViewDraw(
    CWindowGc& aGc,
    const TRect& aTargetRect,
    CFont* aFont,
    TUint16 aPressedMask
)
{
    const TSize size = aTargetRect.Size();

    // Bersihkan hanya area yang diminta Window Server untuk redraw.
    aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    aGc.SetBrushColor(KRgbBlack);
    aGc.SetPenStyle(CGraphicsContext::ENullPen);
    aGc.Clear(aTargetRect);
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);

    const TRect gameRect = ComputeGameRect(size);

    if (gFrameBitmap != NULL)
    {
        const TUint32 convertStart = static_cast<TUint32>(User::FastCounter());
        const TBool converted = ConvertFrame();
        gConvertPerfTicks += static_cast<TUint32>(User::FastCounter()) - convertStart;

        if (converted)
        {
            const TUint32 blitStart = static_cast<TUint32>(User::FastCounter());
            aGc.BitBlt(gameRect.iTl, gFrameBitmap);
            gBlitPerfTicks += static_cast<TUint32>(User::FastCounter()) - blitStart;
            ++gDrawCount;
        }
    }
    else
    {
        // Bitmap gagal dibuat: tampilkan pesan kesalahan, bukan layar kosong.
        aGc.SetBrushColor(TRgb(0x80, 0x00, 0x00));
        aGc.SetPenColor(KRgbWhite);
        aGc.DrawRect(gameRect);

        if (aFont != NULL)
        {
            TBuf<48> msg;
            msg.Copy(_L("BITMAP ERR "));
            msg.AppendNum(gInitError);

            aGc.UseFont(aFont);
            aGc.DrawText(msg, TPoint(gameRect.iTl.iX + 8, gameRect.iTl.iY + 40));
            aGc.DiscardFont();
        }
    }

    // Tombol sentuh transparan ditumpangkan di atas framebuffer.
    DrawControls(aGc, size, aFont, aPressedMask);

    if (aFont != NULL)
    {
        aGc.UseFont(aFont);
        aGc.SetPenColor(TRgb(0xA0, 0xA8, 0xC0));
        aGc.SetBrushStyle(CGraphicsContext::ENullBrush);

        if (gStatus.Length() > 0)
            aGc.DrawText(gStatus, TPoint(gStatusX, gStatusY1));

        if (gStatus2.Length() > 0)
            aGc.DrawText(gStatus2, TPoint(gStatusX, gStatusY2));

        aGc.DiscardFont();
    }
}
