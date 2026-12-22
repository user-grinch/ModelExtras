#include "pch.h"
#include "frame.h"
#include <rw/rpworld.h>
#include <CVisibilityPlugins.h>

void FrameUtil::SetRotationX(RwFrame *frame, float angle)
{
    if (!frame) return;
    RwFrameRotate(frame, (RwV3d *)0x008D2E00, (RwReal)angle, rwCOMBINEPRECONCAT);
    RwFrameUpdateObjects(frame);
}

void FrameUtil::SetRotationY(RwFrame *frame, float angle)
{
    if (!frame) return;
    RwFrameRotate(frame, (RwV3d *)0x008D2E0C, (RwReal)angle, rwCOMBINEPRECONCAT);
    RwFrameUpdateObjects(frame);
}

void FrameUtil::DestroyNodeHierarchyRecursive(RwFrame * frame)
{
    if (frame == nullptr)
    {
        return;
    }

    RwFrame * child = frame->child;
    while (child)
    {
        RwFrame * next = child->next;
        DestroyNodeHierarchyRecursive(child);
        child = next;
    }

    RpAtomic * atomic = (RpAtomic *)GetFirstObject(frame);
    if (atomic != nullptr)
    {
        RpClump * clump = atomic->clump;
        if (clump)
        {
            RpClumpRemoveAtomic(clump, atomic);
        }
        RpAtomicDestroy(atomic);
    }

    RwFrameDestroy(frame);
}

void FrameUtil::HideAllAtomicsExcept(RwFrame *frame, int indexToKeep)
{
    if (frame && !rwLinkListEmpty(&frame->objectList))
    {
        RwObjectHasFrame *atomic;
        RwLLLink *current = rwLinkListGetFirstLLLink(&frame->objectList);
        RwLLLink *end = rwLinkListGetTerminator(&frame->objectList);
        int currentIndex = 0;

        while (current != end)
        {
            atomic = rwLLLinkGetData(current, RwObjectHasFrame, lFrame);

            if (currentIndex == indexToKeep)
                atomic->object.flags |= rpATOMICRENDER;
            else
                atomic->object.flags &= ~rpATOMICRENDER;

            current = rwLLLinkGetNext(current);
            currentIndex++;
        }
    }
}

void FrameUtil::StoreChilds(RwFrame *parent, std::vector<RwFrame *> &store)
{
    RwFrame *child = parent->child;

    while (child)
    {
        store.push_back(child);
        child = child->next;
    }
}

void FrameUtil::ShowAllAtomics(RwFrame *frame)
{
    if (!frame) return;
    if (!rwLinkListEmpty(&frame->objectList))
    {
        RwObjectHasFrame *atomic;

        RwLLLink *current = rwLinkListGetFirstLLLink(&frame->objectList);
        RwLLLink *end = rwLinkListGetTerminator(&frame->objectList);

        do
        {
            atomic = rwLLLinkGetData(current, RwObjectHasFrame, lFrame);
            atomic->object.flags |= rpATOMICRENDER; // clear

            current = rwLLLinkGetNext(current);
        } while (current != end);
    }
}

void FrameUtil::HideAllAtomics(RwFrame *frame)
{
    if (!frame) return;
    if (!rwLinkListEmpty(&frame->objectList))
    {
        RwObjectHasFrame *atomic;

        RwLLLink *current = rwLinkListGetFirstLLLink(&frame->objectList);
        RwLLLink *end = rwLinkListGetTerminator(&frame->objectList);

        while (current != end)
        {
            atomic = rwLLLinkGetData(current, RwObjectHasFrame, lFrame);
            atomic->object.flags &= ~rpATOMICRENDER;

            current = rwLLLinkGetNext(current);
        }
    }
}

void FrameUtil::HideAllChilds(RwFrame *parent_frame)
{
    if (!parent_frame) return;
    RwFrame *child = parent_frame->child;
    while (child)
    {
        FrameUtil::HideAllAtomics(child);
        child = child->next;
    }
    FrameUtil::HideAllAtomics(parent_frame);
}

void FrameUtil::ShowAllChilds(RwFrame *parent_frame)
{
    if (!parent_frame) return;
    RwFrame *child = parent_frame->child;
    while (child)
    {
        FrameUtil::ShowAllAtomics(child);
        child = child->next;
    }
    FrameUtil::ShowAllAtomics(parent_frame);
}

bool FrameUtil::IsAtomicVisible(RwFrame* frame) {
    if (!frame) return true;

    if (!rwLinkListEmpty(&frame->objectList)) {
        RwObjectHasFrame *atomic;
        RwLLLink *current = rwLinkListGetFirstLLLink(&frame->objectList);
        RwLLLink *end = rwLinkListGetTerminator(&frame->objectList);

        bool hasAtomics = false;
        do {
            atomic = rwLLLinkGetData(current, RwObjectHasFrame, lFrame);
            hasAtomics = true;
            if (atomic->object.flags & rpATOMICRENDER) {
                return true;
            }

            current = rwLLLinkGetNext(current);
        } while (current != end);

        if (hasAtomics) {
            return false;
        }
    }

    return true;
}

bool FrameUtil::IsOkAtomicVisible(RwFrame* frame) {
    if (!frame) return true;

    if (!IsAtomicVisible(frame)) {
        return false;
    }

    const char *frameName = GetFrameNodeName(frame);
    if (frame == frame->root || (frameName && (
        strcmp(frameName, "chassis") == 0 ||
        strcmp(frameName, "chassis_dummy") == 0 ||
        strcmp(frameName, "chassis_vlo") == 0 ||
        strcmp(frameName, "Root") == 0))) {
        return true;
    }

    // Check if this component dummy has child damage parts (e.g. bump_front_ok, wing_lf_ok)
    RwFrame *child = frame->child;
    while (child) {
        const char *childName = GetFrameNodeName(child);
        if (childName && strstr(childName, "_ok")) {
            if (!IsAtomicVisible(child)) {
                return false;
            }
        }
        child = child->next;
    }

    return true;
}
