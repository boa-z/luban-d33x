
#include "../../lvgl_public.h"
#if LV_USE_THORVG_INTERNAL

#ifndef _TVG_ENGINE_FACTORY_H_
#define _TVG_ENGINE_FACTORY_H_

#include "tvgRender.h"

typedef tvg::RenderMethod* (*TvgRenderEngineFactory)(void);

void tvgSetRenderEngineFactory(TvgRenderEngineFactory factory);
TvgRenderEngineFactory tvgGetRenderEngineFactory(void);

#endif

#endif
