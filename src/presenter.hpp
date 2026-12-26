#pragma once
#include "nh_lab.h"
#include "onh/archive.hpp"
void init_presenter(NhPresenter &, const std::filesystem::path &, const onh::Archive &);
void report_presenter();
