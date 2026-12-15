# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ecm_add_tests(
    tsscannertest.cpp
    descriptiontest.cpp
    casttest.cpp
    filetest.cpp
    wfdtest.cpp
    LINK_LIBRARIES tellycore Qt6::Test
)
