#include "modelinfomgr.h"
#include "pch.h"

#include <CCamera.h>
#include <CPools.h>
#include <CTxdStore.h>
#include <NodeName.h>
#include <RenderWare.h>
#include <rpworld.h>
#include <rwcore.h>
#include <rwplcore.h>
#include <string_view>
#include <winuser.h>

#include "features/carcols.h"
#include "features/dirtfx.h"
#include "features/plate.h"
#include "features/remap.h"
#include "features/sirens.h"
#include "features/lights/manager.h"
#include "defines.h"
#include "utils/meevents.h"
#include "utils/texmgr.h"
#include "utils/mathutil.h"
#include "utils/car.h"

using namespace plugin;

extern int GetSirenIndex(CVehicle *pVeh, RpMaterial *pMat);
extern int GetStrobeIndex(CVehicle *pVeh, RpMaterial *pMat);

static CVehicle *pCurVeh = nullptr;

static constexpr uint32_t RwFrameForAllObjectsAddr = 0x7F1200;
static constexpr uint32_t RwFrameAddChildAddr = 0x7F0B00;
static constexpr uint32_t GetCurrentAtomicObjectCBAddr = 0x6D33B0;

static void LogSkippedUpgradePart() {
  static int count = 0;
  if (count < 10) {
    ++count;
    LOG_VERBOSE("[Core] Skipped an upgrade part, the vehicle model has no frame for "
                "that slot");
    if (count == 10) {
      LOG_VERBOSE("[Core] Silencing further upgrade slot messages");
    }
  }
}

static RwFrame *UpgradeFrameForAllObjects(RwFrame *frame,
                                          RwObjectCallBack callback,
                                          void *data) {
  if (!frame) {
    if (data && callback == reinterpret_cast<RwObjectCallBack>(
                                GetCurrentAtomicObjectCBAddr)) {
      *reinterpret_cast<void **>(data) = nullptr;
    }
    LogSkippedUpgradePart();
    return frame;
  }
  return RwFrameForAllObjects(frame, callback, data);
}

static RwFrame *UpgradeFrameAddChild(RwFrame *parent, RwFrame *child) {
  if (!parent) {
    LogSkippedUpgradePart();
    return parent;
  }
  return RwFrameAddChild(parent, child);
}

static size_t GuardUpgradeFrameCalls(uint32_t start, uint32_t end) {
  size_t patched = 0;
  for (uint32_t addr = start; addr < end; ++addr) {
    if (*reinterpret_cast<uint8_t *>(addr) != 0xE8) {
      continue;
    }

    uint32_t target = addr + 5 + *reinterpret_cast<int32_t *>(addr + 1);
    if (target == RwFrameForAllObjectsAddr) {
      patch::ReplaceFunctionCall(
          addr, reinterpret_cast<void *>(UpgradeFrameForAllObjects));
      ++patched;
    } else if (target == RwFrameAddChildAddr) {
      patch::ReplaceFunctionCall(
          addr, reinterpret_cast<void *>(UpgradeFrameAddChild));
      ++patched;
    }
  }
  return patched;
}

void ModelInfoMgr::ResetEditableMaterials(RpClump *clump) {
  (void)clump;
  for (auto it = m_RestoreEntries.rbegin(); it != m_RestoreEntries.rend(); ++it) {
    if (it->m_pAddress) {
      *reinterpret_cast<void **>(it->m_pAddress) = it->m_pValue;
    }
  }
  m_RestoreEntries.clear();

  for (auto it = m_SurfPropsRestoreEntries.rbegin(); it != m_SurfPropsRestoreEntries.rend(); ++it) {
    if (it->m_pMaterial) {
      it->m_pMaterial->surfaceProps = it->m_SurfProps;
    }
  }
  m_SurfPropsRestoreEntries.clear();

  // Restore vanilla editable-material entries (e.g. glass zeroing for open windows).
  // The original atomic callback at 0x4C83E0 writes {pointer, value} pairs to the
  // static buffer at 0xB4DBE8, terminated by a null pointer.  Since we replaced
  // the original ResetEditableMaterials (0x4C8460), we must drain that list ourselves.
  auto *pStore = reinterpret_cast<uintptr_t *>(0xB4DBE8);
  while (*pStore) {
    *reinterpret_cast<uintptr_t *>(*pStore) = *(pStore + 1);
    pStore += 2;
  }

  pCurVeh = nullptr;
}

void ModelInfoMgr::ReloadConfig() {
  ms_LightSurfaceProps = *reinterpret_cast<RwSurfaceProperties *>(0x8A645C);
}

void ModelInfoMgr::Init() {
  m_RestoreEntries.reserve(256);
  m_SurfPropsRestoreEntries.reserve(256);

  ReloadConfig();

  patch::Nop(0x4C8E53, 5);
  patch::Nop(0x4C8F6E, 5);

  size_t guarded = GuardUpgradeFrameCalls(0x6D3300, 0x6D3C00);
  guarded += GuardUpgradeFrameCalls(0x6DF900, 0x6DFC00);
  if (guarded > 0) {
    LOG_VERBOSE("[Core] Guarded {} vehicle upgrade frame calls", guarded);
  } else {
    LOG(ERROR) << "[Core] Found no vehicle upgrade frame calls to guard, the "
                  "addresses may have moved";
  }

  patch::ReplaceFunctionCall(
      0x5532A9, reinterpret_cast<void *>(ModelInfoMgr::SetupRender));
  patch::ReplaceFunction(
      0x4C8220, reinterpret_cast<void *>(ModelInfoMgr::SetEditableMaterialsCB));
  patch::ReplaceFunction(
      0x4C8460, reinterpret_cast<void *>(ModelInfoMgr::ResetEditableMaterials));

  Events::vehicleDtorEvent += [](CVehicle *vehicle) {
    if (pCurVeh == vehicle) {
      pCurVeh = nullptr;
    }
    ModelInfoMgr::ResetVehicle(vehicle);
  };

  MEEvents::vehRenderEvent.before += [](CVehicle *pVeh) {
    if (!pVeh || pVeh->m_nType != ENTITY_TYPE_VEHICLE || !pVeh->m_pRwClump) {
      return;
    }

    auto &data = m_VehData.Get(pVeh);
    if (data.pLastClump && data.pLastClump != pVeh->m_pRwClump) {
      ModelInfoMgr::ResetVehicle(pVeh);
    }

    if (pVeh->m_nVehicleSubClass == VEHICLE_BIKE) {
      pVeh->UpdateRwFrame();
    }

    if (data.nFrameCount > 10) {
      ModelInfoMgr::OnRender(pVeh);
    } else if (data.nFrameCount == 10) {
      data.pLastClump = pVeh->m_pRwClump;
      ModelInfoMgr::FindDummies(
          pVeh, reinterpret_cast<RwFrame *>(pVeh->m_pRwClump->object.parent));
      data.nFrameCount++;
    } else {
      data.nFrameCount++;
    }
  };

  MEEvents::heliRenderEvent.after += [](CVehicle *pVeh) {
    if (!pVeh || pVeh->m_nType != ENTITY_TYPE_VEHICLE) {
      return;
    }

    uint16_t modelIndex = static_cast<uint16_t>(pVeh->m_nModelIndex);
    if (CModelInfo::IsHeliModel(modelIndex)) {
      if (!pVeh->m_pRwClump) {
        return;
      }
      auto &data = m_VehData.Get(pVeh);
      if (data.pLastClump && data.pLastClump != pVeh->m_pRwClump) {
        ModelInfoMgr::ResetVehicle(pVeh);
      }
      if (data.nFrameCount > 10) {
        ModelInfoMgr::OnRender(pVeh);
      } else if (data.nFrameCount == 10) {
        data.pLastClump = pVeh->m_pRwClump;
        ModelInfoMgr::FindDummies(
            pVeh, reinterpret_cast<RwFrame *>(pVeh->m_pRwClump->object.parent));
        data.nFrameCount++;
      } else {
        data.nFrameCount++;
      }
    }
  };

  // Render scene event fires at 0x53EABF (immediately before RenderScene 0x53DF40).
  // At this point, camera frustum and physics matrices are completely up to date.
  // Rendering off-screen vehicles here ensures their directional shadows and coronas
  // are stored in the CURRENT frame's shadow pass (sub_70A960) with ZERO latency.
  // This eliminates both 1-frame camera turn flicker and high-speed stuttering.
  Events::renderSceneEvent.before += []() {
    for (CVehicle *pVeh : CPools::ms_pVehiclePool) {
      if (!pVeh || pVeh->m_nType != ENTITY_TYPE_VEHICLE) {
        continue;
      }

      auto &data = m_VehData.Get(pVeh);
      if (!pVeh->m_pRwClump) {
        if (data.pLastClump) {
          ModelInfoMgr::ResetVehicle(pVeh);
        }
        continue;
      }

      if (data.pLastClump && data.pLastClump != pVeh->m_pRwClump) {
        ModelInfoMgr::ResetVehicle(pVeh);
      }

      if (pVeh->GetIsOnScreen()) {
        continue;
      }

      if (pVeh->m_nVehicleSubClass == VEHICLE_BMX || pVeh->m_nVehicleSubClass == VEHICLE_TRAILER) {
        continue;
      }

      if (MathUtil::DistanceSquared(pVeh->GetPosition(), TheCamera.GetPosition()) > (120.0f * 120.0f)) {
        continue;
      }

      CarUtil::SyncRwFrame(pVeh);

      if (pVeh->m_pTrailer && !pVeh->m_pTrailer->GetIsOnScreen()) {
        pVeh->m_pTrailer->UpdateRwFrame();
      }

      if (data.nFrameCount > 10) {
        ModelInfoMgr::OnRender(pVeh);
      } else if (data.nFrameCount == 10) {
        data.pLastClump = pVeh->m_pRwClump;
        ModelInfoMgr::FindDummies(
            pVeh, reinterpret_cast<RwFrame *>(pVeh->m_pRwClump->object.parent));
        data.nFrameCount++;
      } else {
        data.nFrameCount++;
      }
    }
  };
}

static std::vector<ModelInfoMgr::ResetCallback_t> resets;

void ModelInfoMgr::RegisterReset(const ResetCallback_t &function) {
  resets.push_back(function);
}

void ModelInfoMgr::ResetVehicle(CVehicle *pVeh) {
  if (!pVeh || pVeh->m_nType != ENTITY_TYPE_VEHICLE) return;
  auto &data = m_VehData.Get(pVeh);
  data.nFrameCount = 0;
  data.pLastClump = nullptr;
  data.m_MatAvail.fill(false);
  data.m_MatStatus.fill(false);
  data.m_SirenStatus.fill(false);
  data.m_SirenFactor.fill(0.0f);
  data.m_StrobeStatus.fill(false);
  for (const auto &cb : resets) {
    cb(pVeh);
  }
}

bool ModelInfoMgr::IsReady(CVehicle *pVeh) {
  if (!pVeh || pVeh->m_nType != ENTITY_TYPE_VEHICLE || !pVeh->m_pRwClump) {
    return false;
  }
  auto &data = m_VehData.Get(pVeh);
  if (data.pLastClump != pVeh->m_pRwClump) {
    if (data.pLastClump != nullptr) {
      ResetVehicle(pVeh);
    }
    return false;
  }
  return data.nFrameCount > 10;
}

void ModelInfoMgr::RegisterRender(const RenderCallback_t &render) {
  renders.push_back(render);
}

void ModelInfoMgr::RegisterDummy(const DummyCallback_t &function) {
  dummies.push_back(function);
}

void ModelInfoMgr::EnableMaterial(CVehicle *pVeh, eMaterialType type) {
  if (type >= 0 && type < eMaterialType::TotalMaterial) {
    auto &data = m_VehData.Get(pVeh);
    data.m_MatStatus[type] = true;
  }
}

void ModelInfoMgr::EnableSirenMaterial(CVehicle *pVeh, int idx, float factor) {
  if (idx >= 0 && idx < static_cast<int>(MAX_LIGHTS)) {
    auto &data = m_VehData.Get(pVeh);
    data.m_SirenStatus[idx] = true;
    data.m_SirenFactor[idx] = factor;
  }
}

void ModelInfoMgr::EnableStrobeMaterial(CVehicle *pVeh, int idx) {
  if (idx >= 0 && idx < static_cast<int>(MAX_LIGHTS)) {
    auto &data = m_VehData.Get(pVeh);
    data.m_StrobeStatus[idx] = true;
  }
}

void ModelInfoMgr::FindDummies(CVehicle *vehicle, RwFrame *frame) {
  if (!frame) {
    return;
  }

  if (RwFrame *nextFrame = frame->child) {
    FindDummies(vehicle, nextFrame);
  }

  if (RwFrame *nextFrame = frame->next) {
    FindDummies(vehicle, nextFrame);
  }

  if (!dummies.empty()) {
    std::string_view nodeName = GetSafeFrameNodeName(frame);
    for (const auto &e : dummies) {
      e(vehicle, frame, nodeName);
    }
  }
}

void ModelInfoMgr::Reload(CVehicle *pVeh) {
  ReloadConfig();
  if (pVeh && pVeh->m_pRwClump) {
    ResetVehicle(pVeh);
    RwFrame *frame =
        reinterpret_cast<RwFrame *>(pVeh->m_pRwClump->object.parent);
    auto &data = m_VehData.Get(pVeh);
    data.pLastClump = pVeh->m_pRwClump;
    data.nFrameCount = 11;
    FindDummies(pVeh, frame);
  }
}

void ModelInfoMgr::OnRender(CVehicle *vehicle) {
  for (const auto &e : renders) {
    e(vehicle);
  }
}

void ModelInfoMgr::RegisterMaterial(const MaterialCallback_t &mat) {
  materials.push_back(mat);
}

void ModelInfoMgr::RegisterMaterialColProvider(
    const MaterialColProviderCallback_t &mat) {
  matColProviders.push_back(mat);
}

void ModelInfoMgr::SetupRender(CVehicle *ptr) {
  if (!ptr) {
    return;
  }
  pCurVeh = ptr;
  auto &data = m_VehData.Get(pCurVeh);
  ptr->SetupRender();

  data.m_MatStatus.fill(false);
  data.m_SirenStatus.fill(false);
  data.m_SirenFactor.fill(0.0f);
  data.m_StrobeStatus.fill(false);
}

MatStateColor ModelInfoMgr::FetchMaterialCol(CVehicle *pVeh, RpMaterial *pMat,
                                             eMaterialType type) {
  MatStateColor col = {DEFAULT_MAT_COL, DEFAULT_MAT_COL};
  for (const auto &e : matColProviders) {
    col = e(pVeh, pMat, type);
    if (col.on != DEFAULT_MAT_COL || col.off != DEFAULT_MAT_COL) {
      break;
    }
  }
  return col;
}

eMaterialType ModelInfoMgr::FetchMaterialType(CVehicle *pVeh,
                                              RpMaterial *pMat) {
  for (const auto &e : materials) {
    eMaterialType type = e(pVeh, pMat);
    if (type != eMaterialType::UnknownMaterial) {
      return type;
    }
  }
  return eMaterialType::UnknownMaterial;
}

RpMaterial *ModelInfoMgr::SetEditableMaterialsCB(RpMaterial *material,
                                                 void *data) {
  (void)data;
  if (!material) {
    return material;
  }

  RwTexture *baseTexture = material->texture;
  if (material->texture) {
    const char *texName = material->texture->name;
    bool isRemapTex = (texName && texName[0] == '#');
    if (isRemapTex) {
      if (CVehicleModelInfo::ms_pRemapTexture) {
        m_RestoreEntries.push_back({&material->texture, material->texture});
        material->texture = CVehicleModelInfo::ms_pRemapTexture;
      }
    } else if (pCurVeh) {
      Remap::ProcessTextures(pCurVeh, material);
      LicensePlate::ProcessTextures(pCurVeh, material);
    }
  }

  eMaterialType iLightIndex =
      pCurVeh ? FetchMaterialType(pCurVeh, material)
              : eMaterialType::UnknownMaterial;

  if (pCurVeh && iLightIndex != eMaterialType::UnknownMaterial &&
      iLightIndex >= 0 && iLightIndex < eMaterialType::TotalMaterial) {
    auto &vData = m_VehData.Get(pCurVeh);

    bool lightOn = false;
    vData.m_MatAvail[iLightIndex] = true;

    float factor = 1.0f;
    int sirenIdx = -1;
    if (iLightIndex == eMaterialType::SirenLight) {
      sirenIdx = GetSirenIndex(pCurVeh, material);
      if (sirenIdx >= 0 && sirenIdx < static_cast<int>(MAX_LIGHTS)) {
        lightOn = vData.m_SirenStatus[sirenIdx];
        if (vData.m_SirenFactor[sirenIdx] > 0.0001f) {
          factor = vData.m_SirenFactor[sirenIdx];
        }
      }
    } else if (iLightIndex == eMaterialType::StrobeLight) {
      int idx = GetStrobeIndex(pCurVeh, material);
      if (idx >= 0 && idx < static_cast<int>(MAX_LIGHTS)) {
        lightOn = vData.m_StrobeStatus[idx];
      }
    } else {
      lightOn = vData.m_MatStatus[iLightIndex];
      if (iLightIndex != eMaterialType::SpotLight &&
          iLightIndex < eMaterialType::EngineOnLed &&
          iLightIndex >= 0 && iLightIndex < eMaterialType::TotalMaterial) {
        VehLightData &lData = LightManager::m_VehData.Get(pCurVeh);
        if (lData.fLightFactor[iLightIndex] > 0.001f) {
          factor = lData.fLightFactor[iLightIndex];
        }
      }
    }

    MatStateColor matCol = FetchMaterialCol(pCurVeh, material, iLightIndex);

    RwRGBA *pColor = RpMaterialGetColor(material);
    m_RestoreEntries.push_back({pColor, *reinterpret_cast<void **>(pColor)});

    if (lightOn) {
      const bool defaultOff = (matCol.off == DEFAULT_MAT_COL);
      float offR = defaultOff ? 0.0f : static_cast<float>(matCol.off.r);
      float offG = defaultOff ? 0.0f : static_cast<float>(matCol.off.g);
      float offB = defaultOff ? 0.0f : static_cast<float>(matCol.off.b);

      pColor->red   = static_cast<RwUInt8>(std::clamp(offR + (matCol.on.r - offR) * factor, 0.0f, 255.0f));
      pColor->green = static_cast<RwUInt8>(std::clamp(offG + (matCol.on.g - offG) * factor, 0.0f, 255.0f));
      pColor->blue  = static_cast<RwUInt8>(std::clamp(offB + (matCol.on.b - offB) * factor, 0.0f, 255.0f));
      if (iLightIndex == eMaterialType::SirenLight && Sirens::IsSirenMaterialTransparent(pCurVeh, sirenIdx)) {
        pColor->alpha = 255;
      }
      m_RestoreEntries.push_back({&material->texture, material->texture});

      if (material->texture) {
        const char *matTexName = material->texture->name;
        if (matTexName && strcmp(matTexName, "vehiclelights128") == 0) {
          material->texture = TextureMgr::FindInDict("vehiclelightson128", material->texture->dict, true);
        } else if (material->texture == TextureMgr::FindInDict("vehiclelights128", material->texture->dict, true)) {
          material->texture = TextureMgr::FindInDict("vehiclelightson128", material->texture->dict, true);
        } else {
          RwTexture *pTex = TextureMgr::FindOnTextureInDict(
              material, material->texture->dict);
          if (pTex) {
            material->texture = pTex;
          } else {
            LOG_VERBOSE("[Lights] Expected an 'on' texture for {} but none found",
                        material->texture->name);
          }
        }
      }
      RwSurfaceProperties origProps = material->surfaceProps;
      m_SurfPropsRestoreEntries.push_back({material, origProps});
      material->surfaceProps = GetLightSurfaceProps(factor, origProps);
    } else {
      pColor->red   = matCol.off.r;
      pColor->green = matCol.off.g;
      pColor->blue  = matCol.off.b;
    }
  } else {
    CRGBA col = {255, 255, 255, 255};
    if (Carcols::GetColor(pCurVeh, material, col)) {
      RwRGBA *pColor = RpMaterialGetColor(material);
      m_RestoreEntries.push_back({pColor, *reinterpret_cast<void **>(pColor)});

      pColor->red = col.r;
      pColor->green = col.g;
      pColor->blue = col.b;
    }
  }

  // Resolve light textures using their original TXD before substituting a
  // generated dirt texture, which deliberately has no dictionary.
  DirtFx::ProcessTextures(pCurVeh, material, baseTexture);
  return material;
}

bool ModelInfoMgr::IsMaterialAvailable(CVehicle *pVeh, eMaterialType type) {
  if (type >= 0 && type < eMaterialType::TotalMaterial) {
    auto &data = m_VehData.Get(pVeh);
    return data.m_MatAvail[type];
  }
  return false;
}
