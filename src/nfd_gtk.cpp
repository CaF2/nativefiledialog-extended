#include <assert.h>
#include <gtk/gtk.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "nfd.h"

/* ============================
   Internal helpers
   ============================ */

namespace {

const char* g_errorstr = nullptr;

void NFDi_SetError(const char* msg)
{
	g_errorstr = msg;
}

template <typename T = void>
T* NFDi_Malloc(size_t bytes)
{
	void* ptr = malloc(bytes);
	if (!ptr)
	{
		NFDi_SetError("Out of memory");
	}
	return static_cast<T*>(ptr);
}

template <typename T>
void NFDi_Free(T* ptr)
{
	assert(ptr);
	free(ptr);
}

struct AsyncResult
{
	nfdresult_t result = NFD_CANCEL;
	const nfdpathset_t* paths = nullptr;
	char* single_path = nullptr;
};

GtkFileFilter* CreateFilter(const nfdnfilteritem_t& item)
{
	GtkFileFilter* filter = gtk_file_filter_new();
	gtk_file_filter_set_name(filter, item.name);

	const char* start = item.spec;
	for (const char* p = item.spec;; ++p)
	{
		if (*p == ',' || *p == '\0')
		{
			char* pattern = g_strdup_printf("*.%.*s", int(p - start), start);
			gtk_file_filter_add_pattern(filter, pattern);
			g_free(pattern);

			if (*p == '\0')
				break;
			start = p + 1;
		}
	}
	return filter;
}

GListModel* BuildFilters(const nfdnfilteritem_t* list, nfdfiltersize_t count)
{
	GListStore* store = g_list_store_new(GTK_TYPE_FILE_FILTER);

	for (nfdfiltersize_t i = 0; i < count; ++i)
	{
		GtkFileFilter* f = CreateFilter(list[i]);
		g_list_store_append(store, f);
		g_object_unref(f);
	}

	GtkFileFilter* all = gtk_file_filter_new();
	gtk_file_filter_set_name(all, "All files");
	gtk_file_filter_add_pattern(all, "*");
	g_list_store_append(store, all);
	g_object_unref(all);

	return G_LIST_MODEL(store);
}

void BlockUntilDone(AsyncResult& r)
{
	while (r.result == NFD_CANCEL && !r.paths && !r.single_path)
	{
		g_main_context_iteration(nullptr, TRUE);
	}
}

} // namespace

/* ============================
   Public API
   ============================ */

const char* NFD_GetError(void)
{
	return g_errorstr;
}

void NFD_ClearError(void)
{
	g_errorstr = nullptr;
}

nfdresult_t NFD_Init(void)
{
	if (!gtk_init_check())
	{
		NFDi_SetError("Failed to initialize GTK4");
		return NFD_ERROR;
	}
	return NFD_OKAY;
}

void NFD_Quit(void) {}

void NFD_FreePathN(nfdnchar_t* path)
{
	assert(path);
	g_free(path);
}

/* ============================
   Open single
   ============================ */

nfdresult_t NFD_OpenDialogN(nfdnchar_t** outPath,
							const nfdnfilteritem_t* filters,
							nfdfiltersize_t count,
							const nfdnchar_t* defaultPath)
{
	GtkFileDialog* dialog = gtk_file_dialog_new();
	AsyncResult r;

	if (filters && count)
	{
		GListModel* model = BuildFilters(filters, count);
		gtk_file_dialog_set_filters(dialog, model);
		g_object_unref(model);
	}

	if (defaultPath && *defaultPath)
	{
		GFile* folder = g_file_new_for_path(defaultPath);
		gtk_file_dialog_set_initial_folder(dialog, folder);
		g_object_unref(folder);
	}

	gtk_file_dialog_open(
		dialog,
		nullptr,
		nullptr,
		[](GObject* src, GAsyncResult* res, gpointer data)
		{
			AsyncResult* r = static_cast<AsyncResult*>(data);
			GError* err = nullptr;
			GFile* file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, &err);

			if (!file)
			{
				if (err)
				{
					NFDi_SetError(err->message);
					g_error_free(err);
					r->result = NFD_ERROR;
				}
				return;
			}

			r->single_path = g_file_get_path(file);
			g_object_unref(file);
			r->result = NFD_OKAY;
		},
		&r);

	BlockUntilDone(r);
	g_object_unref(dialog);

	if (r.result == NFD_OKAY)
	{
		*outPath = r.single_path;
	}
	return r.result;
}

/* ============================
   Open multiple
   ============================ */

nfdresult_t NFD_OpenDialogMultipleN(const nfdpathset_t** outPaths,
									const nfdnfilteritem_t* filters,
									nfdfiltersize_t count,
									const nfdnchar_t* defaultPath)
{
	GtkFileDialog* dialog = gtk_file_dialog_new();
	AsyncResult r;

	if (filters && count)
	{
		GListModel* model = BuildFilters(filters, count);
		gtk_file_dialog_set_filters(dialog, model);
		g_object_unref(model);
	}

	if (defaultPath && *defaultPath)
	{
		GFile* folder = g_file_new_for_path(defaultPath);
		gtk_file_dialog_set_initial_folder(dialog, folder);
		g_object_unref(folder);
	}

	gtk_file_dialog_open_multiple(
		dialog,
		nullptr,
		nullptr,
		[](GObject* src, GAsyncResult* res, gpointer data)
		{
			AsyncResult* r = static_cast<AsyncResult*>(data);
			GError* err = nullptr;
			GListModel* files =
				gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(src), res, &err);

			if (!files)
			{
				if (err)
				{
					NFDi_SetError(err->message);
					g_error_free(err);
					r->result = NFD_ERROR;
				}
				return;
			}

			r->paths = static_cast<const nfdpathset_t*>(files);
			r->result = NFD_OKAY;
		},
		&r);

	BlockUntilDone(r);
	g_object_unref(dialog);

	if (r.result == NFD_OKAY)
	{
		*outPaths = r.paths;
	}
	return r.result;
}

/* ============================
   Save
   ============================ */

nfdresult_t NFD_SaveDialogN(nfdnchar_t** outPath,
							const nfdnfilteritem_t* filters,
							nfdfiltersize_t count,
							const nfdnchar_t* defaultPath,
							const nfdnchar_t* defaultName)
{
	GtkFileDialog* dialog = gtk_file_dialog_new();
	AsyncResult r;

	if (filters && count)
	{
		GListModel* model = BuildFilters(filters, count);
		gtk_file_dialog_set_filters(dialog, model);
		g_object_unref(model);
	}

	if (defaultPath && *defaultPath)
	{
		GFile* folder = g_file_new_for_path(defaultPath);
		gtk_file_dialog_set_initial_folder(dialog, folder);
		g_object_unref(folder);
	}

	if (defaultName && *defaultName)
	{
		gtk_file_dialog_set_initial_name(dialog, defaultName);
	}

	gtk_file_dialog_save(
		dialog,
		nullptr,
		nullptr,
		[](GObject* src, GAsyncResult* res, gpointer data)
		{
			AsyncResult* r = static_cast<AsyncResult*>(data);
			GError* err = nullptr;
			GFile* file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);

			if (!file)
			{
				if (err)
				{
					NFDi_SetError(err->message);
					g_error_free(err);
					r->result = NFD_ERROR;
				}
				return;
			}

			r->single_path = g_file_get_path(file);
			g_object_unref(file);
			r->result = NFD_OKAY;
		},
		&r);

	BlockUntilDone(r);
	g_object_unref(dialog);

	if (r.result == NFD_OKAY)
	{
		*outPath = r.single_path;
	}
	return r.result;
}

/* ============================
   Pick folder
   ============================ */

nfdresult_t NFD_PickFolderN(nfdnchar_t** outPath, const nfdnchar_t* defaultPath)
{
	GtkFileDialog* dialog = gtk_file_dialog_new();
	AsyncResult r;

	if (defaultPath && *defaultPath)
	{
		GFile* folder = g_file_new_for_path(defaultPath);
		gtk_file_dialog_set_initial_folder(dialog, folder);
		g_object_unref(folder);
	}

	gtk_file_dialog_select_folder(
		dialog,
		nullptr,
		nullptr,
		[](GObject* src, GAsyncResult* res, gpointer data)
		{
			AsyncResult* r = static_cast<AsyncResult*>(data);
			GError* err = nullptr;
			GFile* file =
				gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(src), res, &err);

			if (!file)
			{
				if (err)
				{
					NFDi_SetError(err->message);
					g_error_free(err);
					r->result = NFD_ERROR;
				}
				return;
			}

			r->single_path = g_file_get_path(file);
			g_object_unref(file);
			r->result = NFD_OKAY;
		},
		&r);

	BlockUntilDone(r);
	g_object_unref(dialog);

	if (r.result == NFD_OKAY)
	{
		*outPath = r.single_path;
	}
	return r.result;
}

/* ============================
   PathSet (GTK4)
   ============================ */

nfdresult_t NFD_PathSet_GetCount(const nfdpathset_t* set, nfdpathsetsize_t* count)
{
	GListModel* model = (GListModel*)set;
	*count = g_list_model_get_n_items(model);
	return NFD_OKAY;
}

nfdresult_t NFD_PathSet_GetPathN(const nfdpathset_t* set,
								 nfdpathsetsize_t index,
								 nfdnchar_t** outPath)
{
	GListModel* model = (GListModel*)set;
	GFile* file = (GFile*)g_list_model_get_item(model, index);
	if (!file)
		return NFD_ERROR;

	*outPath = g_file_get_path(file);
	g_object_unref(file);
	return NFD_OKAY;
}

void NFD_PathSet_Free(const nfdpathset_t* set)
{
	g_object_unref((GListModel*)set);
}

