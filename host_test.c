/* Stands in for the game: same DLLs, an invisible window, and a picture of the result. */
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <d3d11.h>
#include <dinput.h>
#include <stdio.h>
static IDXGISwapChain *chain; static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static IDirectInputDevice8A *kb; static BYTE *keys;
static ID3D11RenderTargetView *rtv;
static int fails;
#define CHECK(c) do{ if(!(c)){printf("FAILED line %d: %s\n",__LINE__,#c);fails++;} }while(0)
static BYTE seen[256];
static void step(int n){ while(n--){ float bg[4]={0.2f,0.4f,0.8f,1}; ID3D11RenderTargetView *now=NULL;
  IDirectInputDevice8_GetDeviceState(kb,256,seen);
  ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&rtv,NULL); ID3D11DeviceContext_ClearRenderTargetView(ctx,rtv,bg);
  IDXGISwapChain_Present(chain,0,0);
  ID3D11DeviceContext_OMGetRenderTargets(ctx,1,&now,NULL); CHECK(now==rtv); if(now) ID3D11RenderTargetView_Release(now); Sleep(10);} }
static void tap(int k){ keys[k]=0x80; step(3); keys[k]=0; step(15); }
static int shot(const char *file){ ID3D11Texture2D *b,*c; D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; int light=0; UINT x,y; FILE *f=fopen(file,"wb");
  BITMAPFILEHEADER h={0}; BITMAPINFOHEADER i={0};
  IDXGISwapChain_GetBuffer(chain,0,&IID_ID3D11Texture2D,(void**)&b); ID3D11Texture2D_GetDesc(b,&d); d.Usage=D3D11_USAGE_STAGING; d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; d.MiscFlags=0;
  ID3D11Device_CreateTexture2D(dev,&d,NULL,&c); ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource*)c,(ID3D11Resource*)b); ID3D11DeviceContext_Map(ctx,(ID3D11Resource*)c,0,D3D11_MAP_READ,0,&m);
  h.bfType=0x4d42; h.bfOffBits=54; h.bfSize=54+d.Width*d.Height*4; i.biSize=40; i.biWidth=d.Width; i.biHeight=-(LONG)d.Height; i.biPlanes=1; i.biBitCount=32; fwrite(&h,14,1,f); fwrite(&i,40,1,f);
  for(y=0;y<d.Height;y++){ BYTE *r=(BYTE*)m.pData+y*m.RowPitch; for(x=0;x<d.Width;x++){ BYTE o[4]={r[x*4+2],r[x*4+1],r[x*4],255}; if(o[0]>240&&o[1]>240&&o[2]>240) light++; fwrite(o,4,1,f);} }
  fclose(f); ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource*)c,0); ID3D11Texture2D_Release(c); ID3D11Texture2D_Release(b); return light; }
int main(void){ DXGI_SWAP_CHAIN_DESC sd={0}; IDirectInput8A *di; HRESULT hr; ID3D11Texture2D *b; int n;
  HWND w=CreateWindowA("STATIC","host",WS_POPUP,0,0,1280,720,NULL,NULL,NULL,NULL);
  sd.BufferCount=1; sd.BufferDesc.Width=1280; sd.BufferDesc.Height=720; sd.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow=w; sd.SampleDesc.Count=1; sd.Windowed=TRUE;
  hr=D3D11CreateDeviceAndSwapChain(NULL,D3D_DRIVER_TYPE_HARDWARE,NULL,D3D11_CREATE_DEVICE_SINGLETHREADED,NULL,0,D3D11_SDK_VERSION,&sd,&chain,&dev,NULL,&ctx);
  if(FAILED(hr)){ hr=D3D11CreateDeviceAndSwapChain(NULL,D3D_DRIVER_TYPE_WARP,NULL,0,NULL,0,D3D11_SDK_VERSION,&sd,&chain,&dev,NULL,&ctx);} CHECK(SUCCEEDED(hr)); if(FAILED(hr)) return 1;
  IDXGISwapChain_GetBuffer(chain,0,&IID_ID3D11Texture2D,(void**)&b); ID3D11Device_CreateRenderTargetView(dev,(ID3D11Resource*)b,NULL,&rtv); ID3D11Texture2D_Release(b);
  CHECK(SUCCEEDED(DirectInput8Create(GetModuleHandle(NULL),0x800,&IID_IDirectInput8A,(void**)&di,NULL)));
  CHECK(SUCCEEDED(IDirectInput8_CreateDevice(di,&GUID_SysKeyboard,&kb,NULL))); IDirectInputDevice8_SetDataFormat(kb,&c_dfDIKeyboard);
  keys=(BYTE*)GetProcAddress(GetModuleHandleA("dinput8.dll"),"test_keys"); CHECK(keys!=NULL); if(!keys) return 1;
  step(5); n=shot("open.bmp"); printf("bright pixels, menu open: %d\n",n); CHECK(n>500);
  { int plain=n; keys[0x51]=0x80; step(3); n=shot("white.bmp"); printf("bright pixels, screen whited out: %d\n",n); CHECK(n>plain*5); keys[0x51]=0; step(15); n=shot("open.bmp"); printf("white gone: %d\n",n); CHECK(n==plain); }
  tap(0x48); tap(0x48); n=shot("count.bmp"); CHECK(n>500);
  tap(0x52); n=shot("closed.bmp"); printf("menu closed: %d\n",n); CHECK(n==0);
  tap(0x52); CHECK(shot("again.bmp")>500);
  step(600); printf(fails?"%d FAILED\n":"ALL OK\n",fails); return fails; }
