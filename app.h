// Copyright (C) 2026 Suyash Jevaria
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "flight.h"
#include <dwmapi.h>
#include <thread>

constexpr int VW=556,VH=672;
constexpr UINT WM_FINISHED=WM_APP+19;
inline wstring explain(const Failure& f){
    wchar_t msg[420]{},code[20]{};
    if(f.code!=E_FAIL)FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,DWORD(f.code),0,msg,420,nullptr);
    swprintf_s(code,20,L"  (0x%08lX)",DWORD(f.code));
    return f.message+code+L"\n"+msg;
}
struct Panel {
    enum Button {MonitorPick,Small,Medium,Full,Double,Triple,Quad,HUD,Generate,Start,Help,N};
    RECT hit[N]={{26,79,530,134},{26,323,105,364},{108,323,187,364},{190,323,269,364},
       {288,323,366,364},{369,323,447,364},{450,323,530,364},
       {26,379,269,416},{288,379,530,416},{26,551,530,602},{26,615,230,651}};
    HWND hwnd=nullptr;
    Displays& displays;
    int monitor,hot=-1,focus=Start,down=-1;
    int scale=96;
    bool tabbing=false,closing=false;
    Flight control;
    std::thread worker;
    wstring issue;
    bool ended=false;
    static constexpr COLORREF bg=RGB(13,18,25),card=RGB(24,33,44),line=RGB(46,60,74),
        text=RGB(240,245,250),muted=RGB(159,177,195),accent=RGB(147,244,192),ink=RGB(11,41,38),
        hover=RGB(34,47,60),warm=RGB(255,194,124);
    explicit Panel(Displays& d):displays(d),monitor(d.primary){
        if(monitor<0)fail(L"Attach a monitor before starting TwinFrame.");
        control.workScale=100;
    }
    ~Panel(){control.stop=true;if(worker.joinable())worker.join();}
    bool armed()const{return worker.joinable();}
    bool locked(int id)const{return armed() && id<Start;}
    int px(int n)const{return MulDiv(n,scale,96);}
    RECT scaled(RECT r)const{return {px(r.left),px(r.top),px(r.right),px(r.bottom)};}
    void box(HDC dc,RECT rect,COLORREF color,int radius=10){
        auto r=scaled(rect);HBRUSH b=CreateSolidBrush(color);
        auto old=SelectObject(dc,b);auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
        RoundRect(dc,r.left,r.top,r.right,r.bottom,px(radius),px(radius));
        SelectObject(dc,pen);SelectObject(dc,old);DeleteObject(b);
    }
    void label(HDC dc,int x,int y,int w,int h,const wstring& value,int size,COLORREF color,int weight=400,UINT align=DT_LEFT){
        HFONT font=CreateFontW(-px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        auto old=SelectObject(dc,font);SetTextColor(dc,color);
        RECT r=scaled({x,y,x+w,y+h});
        DrawTextW(dc,value.c_str(),int(value.size()),&r,align|DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        SelectObject(dc,old);DeleteObject(font);
    }
    void draw(HDC dc){
        SetBkMode(dc,TRANSPARENT);box(dc,{0,0,VW+1,VH+1},bg,0);
        auto& mon=displays.monitors[monitor];
        auto gpu=displays.adapters[mon.adapter].name;
        int hz=refreshRate(mon);
        bool running=armed();auto state=control.state.load();
        bool ready=control.updated!=0;
        auto num=[](int n){return std::to_wstring(n);};
        auto centered=[&](RECT r,const wstring& s,int size,COLORREF col,int wt=600){
            label(dc,r.left,r.top,r.right-r.left,r.bottom-r.top,s,size,col,wt,DT_CENTER);
        };
        auto chip=[&](int id,bool on=false){box(dc,hit[id],on?RGB(36,72,67):hot==id&&!locked(id)?hover:card,14);};
        auto icon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101));
        DrawIconEx(dc,px(24),px(17),icon,px(44),px(44),0,nullptr,DI_NORMAL);
        label(dc,80,10,280,35,L"TwinFrame   /   Flight Lab",22,text,650);
        label(dc,81,43,305,20,L"RSS / RO     +     Frame interpolation",13,accent,600);
        label(dc,340,19,188,38,!running?L"Idle":state==Controls::Starting?L"Starting":
            state==Controls::Paused?L"Ready   Ctrl+Alt+F":state==Controls::Waiting?L"Focus paused":L"Capturing",
            16,running?accent:muted,600,DT_RIGHT);
        chip(MonitorPick);
        label(dc,40,84,450,24,gpu,17,text,600);
        label(dc,40,106,455,22,L"Display "+num(monitor+1)+L"   /   "+num(mon.width())+L" \u00d7 "+num(mon.height())+
            L"   /   "+num(hz)+L" Hz    /    Native input",14,muted);
        if(displays.monitors.size()>1)label(dc,480,80,35,50,L"\u25be",16,accent);
        box(dc,{26,148,530,278},RGB(20,33,42),18);
        for(int i=0;i<3;i++){
            int x=43+i*164;
            int n=i==0?int(control.captured):i==1?int(control.generated):int(control.shown);
            label(dc,x,160,155,23,i==0?L"CAPTURED":i==1?L"GENERATED":control.measured?L"DXGI SHOWN":L"SUBMITTED",13,muted,650);
            label(dc,x,181,150,49,ready?num(n):L"\u2014",35,i==2?accent:text,650);
        }
        {std::lock_guard<std::mutex> lock(control.guard);
            label(dc,43,240,474,24,control.detail.empty()?L"FPS and 1% lows appear after sampling. No fixed cap needed.":control.detail,14,muted);
            label(dc,30,427,500,25,control.sensor.empty()?L"GPU load and VRAM appear while the profile is running.":control.sensor,14,text,600);
            auto val=[&](int x){return x<0?wstring(L"--"):num(x);};
            label(dc,30,453,500,22,L"Busiest CPU  "+val(control.cpu)+L"%    /    Free RAM  "+val(control.avail)+L" MiB    /    Page-ins  "+val(control.pageIn)+L"/s",14,muted);
            label(dc,30,476,500,24,L"Focus KSP for automatic capture. Ctrl+Alt+F pauses or resumes.",14,muted);
            label(dc,30,507,500,28,control.recommendation.empty()?L"Motion resolution only affects generated frames.":control.recommendation,14,accent,550);
        }
        label(dc,27,285,240,32,L"Motion resolution",15,muted,600);
        label(dc,290,285,230,32,L"Maximum multiplier",15,muted,600);
        auto option=[&](int id,bool on,const wstring& name){chip(id,on);centered(hit[id],name,15,on?accent:text);};
        option(Small,control.workScale==75,L"75%");option(Medium,control.workScale==80,L"80%");option(Full,control.workScale==100,L"100%");
        for(int i=2;i<=4;i++)option(Double+i-2,control.maxFactor==i,num(i)+L"\u00d7");
        option(HUD,control.hud,control.hud?L"HUD    On":L"HUD    Off");
        option(Generate,control.generation,control.generation?L"Interpolate    Auto":L"Real frames only");
        box(dc,hit[Start],running?RGB(66,44,43):hot==Start?RGB(179,255,216):accent,18);
        centered(hit[Start],running?L"Stop Flight Lab":L"Start Flight Lab",19,running?warm:ink,700);
        label(dc,27,615,242,30,L"Flight controls  \u2197",15,hot==Help?text:accent,600);
        label(dc,230,615,300,30,L"Ctrl+Alt+F    Select or pause",14,muted,400,DT_RIGHT);
        label(dc,27,642,501,22,L"Select an existing borderless window. Flight Lab never starts a game.",13,muted);
        if(tabbing){auto r=scaled(hit[focus]);InflateRect(&r,2,2);DrawFocusRect(dc,&r);}
    }
    void paint(HDC dc){
        HDC mem=CreateCompatibleDC(dc);
        auto bmp=CreateCompatibleBitmap(dc,px(VW),px(VH));auto old=SelectObject(mem,bmp);
        draw(mem);BitBlt(dc,0,0,px(VW),px(VH),mem,0,0,SRCCOPY);
        SelectObject(mem,old);DeleteObject(bmp);DeleteDC(mem);
    }
    void start(){
        if(armed()){control.stop=true;return;}
        control.sensor.clear();control.recommendation.clear();control.detail.clear();
        control.avail=control.cpu=control.pageIn=-1;
        control.stop=false;control.updated=0;control.samples.clear();control.realAge.clear();control.clearReadings();
        ended=false;issue.clear();control.state=Controls::Starting;
        const auto selected=displays.monitors[monitor].desc.Monitor;

        worker=std::thread([this,selected](){
            HRESULT result=RoInitialize(RO_INIT_MULTITHREADED);
            try{
                check(result,L"Initialize WinRT");
                Displays d;
                auto it=std::find_if(d.monitors.begin(),d.monitors.end(),[&](const Monitor& m){return m.desc.Monitor==selected;});
                if(it==d.monitors.end())fail(L"Display layout changed. Please restart TwinFrame.");
                Gpu g(d.adapters[it->adapter]);
                control.w=control.h=0;fly(d,*it,g,control);
            }catch(const Failure& f){issue=explain(f);}
            catch(...){issue=L"Could not start the frame generator.";}
            if(SUCCEEDED(result))RoUninitialize();
            PostMessageW(hwnd,WM_FINISHED,0,0);
        });
    }
    void finish(){
        if(armed())worker.join();
        ended=control.state==Controls::Ended;
        control.state=Controls::Idle;
        if(closing){DestroyWindow(hwnd);return;}
        if(!issue.empty())MessageBoxW(hwnd,issue.c_str(),L"TwinFrame",MB_OK|MB_ICONERROR);
    }
    void action(int id){
        if(id<0||locked(id))return;
        if(id==MonitorPick)monitor=(monitor+1)%int(displays.monitors.size());
        if(id>=Small&&id<=Full)control.workScale=id==Small?75:id==Medium?80:100;
        if(id>=Double&&id<=Quad)control.maxFactor=id-Double+2;
        if(id==HUD)control.hud=!control.hud;
        if(id==Generate)control.generation=!control.generation;
        if(id==Start)start();
        if(id==Help)MessageBoxW(hwnd,L"Use the display connected to the GTX 1660. Focus the existing native borderless window, then press Ctrl+Alt+F. Switch away to pause.\n\n"
            L"Hold Ctrl+Alt and press:\nF   Bind or pause    H   Toggle HUD\nM   Cycle maximum    V   Vector tint\nL   Compare real frames only    Q   Stop\n\n"
            L"Input FPS is a capture proxy. 1% lows need 100 intervals. CPU and GPU readings are system-wide. Interpolation buffers captured images and can add delay. No game settings are changed.\n\n"
            L"TwinFrame Flight Lab by Suyash Jevaria. GPL-3.0-only.",L"Flight controls",MB_OK);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    int at(LPARAM lp)const{
        POINT p{short(LOWORD(lp)),short(HIWORD(lp))};
        for(int i=0;i<N;i++){auto r=scaled(hit[i]);if(PtInRect(&r,p))return i;}return -1;
    }
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){
        if(m==WM_NCCREATE){
            auto* self=static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);
            self->hwnd=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        auto* self=reinterpret_cast<Panel*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(!self)return DefWindowProcW(w,m,a,b);
        Panel& p=*self;
        switch(m){
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);p.paint(dc);EndPaint(w,&ps);return 0;}
        case WM_TIMER:{
            static int previous=-1;
            int state=p.control.state;
            if(state!=previous){
                previous=state;
                const wchar_t* suffix=state==Controls::Paused?L"Ready - Ctrl+Alt+F":
                    state==Controls::Running?L"Capturing":state==Controls::Waiting?L"Focus paused":
                    state==Controls::Starting?L"Starting":L"Idle";
                SetWindowTextW(w,(wstring(L"TwinFrame Flight Lab 1.3.0 | ")+suffix+L" | Suyash Jevaria").c_str());
            }
            if(p.armed()&&!IsIconic(w))InvalidateRect(w,nullptr,FALSE);
            return 0;
        }
        case WM_MOUSEMOVE:{
            int id=p.at(b);
            if(id!=p.hot){p.hot=id;InvalidateRect(w,nullptr,FALSE);}
            TRACKMOUSEEVENT evt{sizeof(evt),TME_LEAVE,w,0};TrackMouseEvent(&evt);
            SetCursor(LoadCursorW(nullptr,MAKEINTRESOURCEW(id>=0&&!p.locked(id)?32649:32512)));return 0;}
        case WM_MOUSELEAVE:p.hot=-1;InvalidateRect(w,nullptr,FALSE);return 0;
        case WM_LBUTTONDOWN:p.down=p.at(b);p.tabbing=false;SetCapture(w);return 0;
        case WM_LBUTTONUP:{
            int id=p.at(b),was=p.down;p.down=-1;ReleaseCapture();
            if(was==id && id>=0){p.focus=id;p.action(id);}return 0;}
        case WM_KEYDOWN:
            if(a==VK_TAB){p.tabbing=true;do{p.focus=(p.focus+N+((GetKeyState(VK_SHIFT)&0x8000)?-1:1))%N;}while(p.locked(p.focus));InvalidateRect(w,nullptr,FALSE);}
            if((a==VK_RETURN||a==VK_SPACE)&&!(b&(1LL<<30)))p.action(p.focus);
            return 0;
        case WM_FINISHED:p.finish();if(!p.closing)InvalidateRect(w,nullptr,FALSE);return 0;
        case WM_CLOSE:if(p.armed()){p.closing=true;p.control.stop=true;return 0;}DestroyWindow(w);return 0;
        case WM_DESTROY:PostQuitMessage(0);return 0;
        case WM_DPICHANGED:{
            p.scale=LOWORD(a);RECT r{0,0,p.px(VW),p.px(VH)};
            AdjustWindowRectExForDpi(&r,DWORD(GetWindowLongPtrW(w,GWL_STYLE)),FALSE,0,p.scale);
            RECT* pos=reinterpret_cast<RECT*>(b);
            SetWindowPos(w,nullptr,pos->left,pos->top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
            InvalidateRect(w,nullptr,FALSE);return 0;}
        }
        return DefWindowProcW(w,m,a,b);
    }
    int open(bool arm=false){
        auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW wcx{};wcx.hInstance=instance;wcx.lpfnWndProc=proc;wcx.lpszClassName=L"TwinFrameFlightLabPanel";
        wcx.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));wcx.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        winCheck(RegisterClassW(&wcx)!=0,L"Register control panel");
        scale=GetDpiForSystem();DWORD style=WS_CAPTION|WS_MINIMIZEBOX|WS_SYSMENU;
        RECT r{0,0,px(VW),px(VH)};
        AdjustWindowRectExForDpi(&r,style,FALSE,0,scale);
        RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
        int width=r.right-r.left,height=r.bottom-r.top;
        HWND w=CreateWindowExW(0,wcx.lpszClassName,L"TwinFrame Flight Lab  \u00b7  Suyash Jevaria",style,work.left+std::max(0,(int(work.right-work.left)-width)/2),
            work.top+std::max(0,(int(work.bottom-work.top)-height)/2),width,height,nullptr,nullptr,instance,this);
        winCheck(w!=nullptr,L"Create controller");
        SendMessageW(w,WM_SETICON,ICON_BIG,(LPARAM)wcx.hIcon);
        SendMessageW(w,WM_SETICON,ICON_SMALL,(LPARAM)LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED));BOOL dark=TRUE;DwmSetWindowAttribute(w,20,&dark,sizeof(dark));
        SetTimer(w,1,500,nullptr);ShowWindow(w,arm?SW_SHOWMINNOACTIVE:SW_SHOWNORMAL);UpdateWindow(w);start();
        MSG msg{};
        while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
        return 0;
    }
};
