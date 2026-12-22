#include "formats/hdf5/hdf5_reader.hpp"

#include <cstdio>
#include <cstring>
#include <sstream>

#ifdef GNSS_HAS_HDF5
#include <hdf5.h>
#endif

namespace gnss::hdf5 {

namespace {
const std::vector<std::string> kEmptyHeaders;
} // namespace

Hdf5Reader::Hdf5Reader(size_t cache_capacity) : cache_(cache_capacity) {}

Hdf5Reader::~Hdf5Reader() {
    close();
}

bool Hdf5Reader::is_supported() noexcept {
#ifdef GNSS_HAS_HDF5
    return true;
#else
    return false;
#endif
}

const Hdf5DatasetInfo* Hdf5Reader::active_dataset() const noexcept {
    if (active_ds_idx_ >= datasets_.size()) return nullptr;
    return &datasets_[active_ds_idx_];
}

size_t Hdf5Reader::row_count() const noexcept {
    const auto* ds = active_dataset();
    return ds ? ds->rows : 0;
}

size_t Hdf5Reader::column_count() const noexcept {
    const auto* ds = active_dataset();
    return ds ? ds->cols : 0;
}

const std::vector<std::string>& Hdf5Reader::headers() const noexcept {
    const auto* ds = active_dataset();
    return ds ? ds->column_names : kEmptyHeaders;
}

#ifdef GNSS_HAS_HDF5

namespace {

std::string class_to_string(H5T_class_t cls) {
    switch (cls) {
        case H5T_INTEGER:  return "Integer";
        case H5T_FLOAT:    return "Float";
        case H5T_STRING:   return "String";
        case H5T_COMPOUND: return "Compound";
        default:           return "Other";
    }
}

herr_t visit_callback(hid_t obj, const char* name, const H5O_info_t* info, void* op_data) {
    if (info->type != H5O_TYPE_DATASET) return 0;
    auto* list = static_cast<std::vector<Hdf5DatasetInfo>*>(op_data);

    hid_t dset = H5Dopen2(obj, name, H5P_DEFAULT);
    if (dset < 0) return 0;

    hid_t space = H5Dget_space(dset);
    hid_t type = H5Dget_type(dset);
    const int ndims = H5Sget_simple_extent_ndims(space);

    if (ndims >= 1 && ndims <= 2) {
        hsize_t dims[2] = {0, 1};
        H5Sget_simple_extent_dims(space, dims, nullptr);

        Hdf5DatasetInfo ds;
        ds.path = std::string("/") + name;
        ds.rows = static_cast<size_t>(dims[0]);
        const H5T_class_t cls = H5Tget_class(type);
        ds.type_desc = class_to_string(cls);

        if (cls == H5T_COMPOUND && ndims == 1) {
            const int nmembers = H5Tget_nmembers(type);
            ds.cols = static_cast<size_t>(nmembers > 0 ? nmembers : 0);
            for (int m = 0; m < nmembers; ++m) {
                char* mname = H5Tget_member_name(type, static_cast<unsigned>(m));
                ds.column_names.emplace_back(mname ? mname : ("field_" + std::to_string(m)));
                if (mname) H5free_memory(mname);
            }
        } else {
            ds.cols = (ndims == 2) ? static_cast<size_t>(dims[1]) : 1;
            for (size_t c = 0; c < ds.cols; ++c) {
                ds.column_names.push_back("col_" + std::to_string(c));
            }
        }
        list->push_back(std::move(ds));
    }

    H5Tclose(type);
    H5Sclose(space);
    H5Dclose(dset);
    return 0;
}

} // namespace

bool Hdf5Reader::open(const std::filesystem::path& path, std::string* error_out) {
    close();
    path_ = path;

    hid_t fid = H5Fopen(path.string().c_str(), H5F_ACC_RDONLY, H5P_DEFAULT);
    if (fid < 0) {
        if (error_out) *error_out = "Failed to open HDF5 file";
        return false;
    }
    file_id_ = static_cast<int64_t>(fid);

#if H5_VERSION_GE(1, 12, 0)
    H5Ovisit3(fid, H5_INDEX_NAME, H5_ITER_NATIVE, visit_callback, &datasets_, H5O_INFO_BASIC);
#else
    H5Ovisit(fid, H5_INDEX_NAME, H5_ITER_NATIVE, visit_callback, &datasets_);
#endif

    if (datasets_.empty()) {
        if (error_out) *error_out = "No readable 1D/2D datasets found in HDF5 file";
        close();
        return false;
    }

    return select_dataset(0);
}

void Hdf5Reader::close() {
    cache_.clear();
    datasets_.clear();
    active_ds_idx_ = 0;
    if (active_dset_id_ >= 0) {
        H5Dclose(static_cast<hid_t>(active_dset_id_));
        active_dset_id_ = -1;
    }
    if (file_id_ >= 0) {
        H5Fclose(static_cast<hid_t>(file_id_));
        file_id_ = -1;
    }
}

bool Hdf5Reader::select_dataset(size_t ds_idx) {
    if (file_id_ < 0 || ds_idx >= datasets_.size()) return false;
    if (active_dset_id_ >= 0) {
        H5Dclose(static_cast<hid_t>(active_dset_id_));
        active_dset_id_ = -1;
    }
    cache_.clear();
    active_ds_idx_ = ds_idx;
    hid_t dset = H5Dopen2(static_cast<hid_t>(file_id_), datasets_[ds_idx].path.c_str(), H5P_DEFAULT);
    if (dset < 0) return false;
    active_dset_id_ = static_cast<int64_t>(dset);
    return true;
}

const ParsedHdf5Row* Hdf5Reader::read_row(size_t row_idx) {
    const auto* ds = active_dataset();
    if (!ds || active_dset_id_ < 0 || row_idx >= ds->rows) return nullptr;
    if (auto* cached = cache_.get(row_idx)) return cached;

    hid_t dset = static_cast<hid_t>(active_dset_id_);
    hid_t fspace = H5Dget_space(dset);
    hid_t dtype = H5Dget_type(dset);
    const int ndims = H5Sget_simple_extent_ndims(fspace);
    const H5T_class_t cls = H5Tget_class(dtype);

    ParsedHdf5Row row;
    row.row_index = row_idx;
    row.cells.resize(ds->cols);

    hsize_t start[2] = {static_cast<hsize_t>(row_idx), 0};
    hsize_t count[2] = {1, static_cast<hsize_t>(ds->cols)};
    H5Sselect_hyperslab(fspace, H5S_SELECT_SET, start, nullptr, count, nullptr);

    if (cls == H5T_FLOAT || cls == H5T_INTEGER) {
        hsize_t mem_dims[1] = {static_cast<hsize_t>(ds->cols)};
        hid_t mspace = H5Screate_simple(1, mem_dims, nullptr);
        if (cls == H5T_FLOAT) {
            std::vector<double> vals(ds->cols, 0.0);
            H5Dread(dset, H5T_NATIVE_DOUBLE, mspace, fspace, H5P_DEFAULT, vals.data());
            for (size_t c = 0; c < ds->cols; ++c) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.6g", vals[c]);
                row.cells[c] = buf;
            }
        } else {
            std::vector<int64_t> vals(ds->cols, 0);
            H5Dread(dset, H5T_NATIVE_INT64, mspace, fspace, H5P_DEFAULT, vals.data());
            for (size_t c = 0; c < ds->cols; ++c) {
                row.cells[c] = std::to_string(vals[c]);
            }
        }
        H5Sclose(mspace);
    } else if (cls == H5T_COMPOUND && ndims == 1) {
        hsize_t mem_dims[1] = {1};
        hid_t mspace = H5Screate_simple(1, mem_dims, nullptr);
        const size_t sz = H5Tget_size(dtype);
        std::vector<uint8_t> raw(sz, 0);
        H5Dread(dset, dtype, mspace, fspace, H5P_DEFAULT, raw.data());
        for (size_t c = 0; c < ds->cols; ++c) {
            const size_t off = H5Tget_member_offset(dtype, static_cast<unsigned>(c));
            hid_t mtype = H5Tget_member_type(dtype, static_cast<unsigned>(c));
            const H5T_class_t mcls = H5Tget_class(mtype);
            const size_t msz = H5Tget_size(mtype);
            char buf[64]{};
            if (mcls == H5T_FLOAT && msz == 8) {
                double v = 0;
                std::memcpy(&v, raw.data() + off, 8);
                std::snprintf(buf, sizeof(buf), "%.6g", v);
            } else if (mcls == H5T_FLOAT && msz == 4) {
                float v = 0;
                std::memcpy(&v, raw.data() + off, 4);
                std::snprintf(buf, sizeof(buf), "%.6g", static_cast<double>(v));
            } else if (mcls == H5T_INTEGER && msz == 8) {
                int64_t v = 0;
                std::memcpy(&v, raw.data() + off, 8);
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
            } else if (mcls == H5T_INTEGER && msz == 4) {
                int32_t v = 0;
                std::memcpy(&v, raw.data() + off, 4);
                std::snprintf(buf, sizeof(buf), "%d", v);
            } else {
                std::snprintf(buf, sizeof(buf), "<%s>", class_to_string(mcls).c_str());
            }
            row.cells[c] = buf;
            H5Tclose(mtype);
        }
        H5Sclose(mspace);
    }

    H5Tclose(dtype);
    H5Sclose(fspace);
    return &cache_.put(row_idx, std::move(row));
}

#else

bool Hdf5Reader::open(const std::filesystem::path&, std::string* error_out) {
    if (error_out) *error_out = "Built without libhdf5 support";
    return false;
}
void Hdf5Reader::close() {}
bool Hdf5Reader::select_dataset(size_t) { return false; }
const ParsedHdf5Row* Hdf5Reader::read_row(size_t) { return nullptr; }

#endif

core::HoverInfo Hdf5Reader::describe_stats() const {
    core::HoverInfo info;
    info.title = "HDF5 File Overview";
    info.subtitle = path_.filename().string() + " • " + std::to_string(datasets_.size()) + " datasets";

    std::ostringstream oss;
    for (size_t i = 0; i < datasets_.size(); ++i) {
        const auto& ds = datasets_[i];
        oss << (i == active_ds_idx_ ? "> " : "  ")
            << "[" << (i + 1) << "] " << ds.path
            << " (" << ds.rows << " x " << ds.cols << ", " << ds.type_desc << ")\n";
    }
    info.details = oss.str();
    return info;
}

core::HoverInfo Hdf5Reader::describe_cell(const ParsedHdf5Row& row, size_t col_idx) const {
    core::HoverInfo info;
    const auto* ds = active_dataset();
    const std::string col_name = (ds && col_idx < ds->column_names.size())
        ? ds->column_names[col_idx]
        : ("col_" + std::to_string(col_idx));
    const std::string val = (col_idx < row.cells.size()) ? row.cells[col_idx] : "(empty)";

    info.title = col_name;
    info.subtitle = (ds ? ds->path : "HDF5") + " • Row #" + std::to_string(row.row_index + 1);
    std::ostringstream oss;
    oss << "Value:   " << val << "\n"
        << "Dataset: " << (ds ? ds->path : "") << "\n"
        << "Type:    " << (ds ? ds->type_desc : "") << "\n"
        << "Row/Col: " << (row.row_index + 1) << " / " << (col_idx + 1);
    info.details = oss.str();
    return info;
}

} // namespace gnss::hdf5
