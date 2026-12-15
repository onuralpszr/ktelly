# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later

ecm_add_tests(
    tsscannertest.cpp
    descriptiontest.cpp
    casttest.cpp
    filetest.cpp
    LINK_LIBRARIES ktellycore Qt6::Test
)
