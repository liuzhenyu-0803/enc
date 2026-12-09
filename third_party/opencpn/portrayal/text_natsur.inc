// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2010 David S. Register.
// OpenCPN Release_5.14.2, libs/s52plib/src/s52plib.cpp.
void s52plib::InitializeNatsurHash() {
  std::unordered_map<int, std::string> surmap({{1, "mud"},
                                               {2, "clay"},
                                               {3, "silt"},
                                               {4, "sand"},
                                               {5, "stone"},
                                               {6, "gravel"},
                                               {7, "pebbles"},
                                               {8, "cobbles"},
                                               {9, "rock"},
                                               {11, "lava"},
                                               {14, "coral"},
                                               {17, "shells"},
                                               {18, "boulder"},
                                               {56, "Bo"},
                                               {51, "Wd"}});
  m_natsur_hash = surmap;
}
