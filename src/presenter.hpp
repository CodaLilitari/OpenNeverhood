#pragma once
#include "nh_lab.h"
#include "onh/archive.hpp"
void init_presenter(NhPresenter &, const std::filesystem::path &, const onh::Archive &);
std::uint32_t movie_key(std::int64_t offset);
void report_presenter();
