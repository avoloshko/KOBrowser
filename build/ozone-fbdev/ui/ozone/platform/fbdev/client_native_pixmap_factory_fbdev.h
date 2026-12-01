// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_FBDEV_CLIENT_NATIVE_PIXMAP_FACTORY_FBDEV_H_
#define UI_OZONE_PLATFORM_FBDEV_CLIENT_NATIVE_PIXMAP_FACTORY_FBDEV_H_

namespace gfx {
class ClientNativePixmapFactory;
}

namespace ui {

// Constructor hook for use in constructor_list.cc
gfx::ClientNativePixmapFactory* CreateClientNativePixmapFactoryFbdev();

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_FBDEV_CLIENT_NATIVE_PIXMAP_FACTORY_FBDEV_H_
