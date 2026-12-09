/*
 * ConnMan GTK GUI
 *
 * Copyright (C) 2015 Intel Corporation. All rights reserved.
 * Author: Jaakko Hannikainen <jaakko.hannikainen@intel.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <locale.h>
#include <string.h>

#include <gio/gio.h>
#include <glib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>

#include "config.h"
#include "connection.h"
#include "dialog.h"
#include "main.h"
#include "status.h"
#include "style.h"
#include "technology.h"
#include "vpn.h"
#include "wireless.h"

struct technology_list_item *technology_create_item(struct technology *tech)
{
	GtkWidget *grid;
	struct technology_list_item *item;
	const gchar *name;

	item = g_malloc(sizeof(*item));
	item->technology = tech;
	name = mnemonic_tech_name(tech->type);

	grid = gtk_grid_new();
	item->item = gtk_list_box_row_new();
	item->icon = gtk_image_new();
	item->label = gtk_label_new_with_mnemonic(name);

	g_object_ref(item->item);
	g_object_ref(item->icon);
	g_object_ref(item->label);

	g_object_set_data(G_OBJECT(item->item), "content",
	                  tech->settings->grid);
	g_object_set_data(G_OBJECT(item->item), "technology-type",
	                  &tech->type);

	style_set_margin(grid, MARGIN_SMALL);
	style_set_margin_start(item->label, MARGIN_SMALL);

	gtk_container_add(GTK_CONTAINER(grid), item->icon);
	gtk_container_add(GTK_CONTAINER(grid), item->label);
	gtk_container_add(GTK_CONTAINER(item->item), grid);

	gtk_widget_show_all(item->item);
	return item;
}

static void free_list_item(struct technology_list_item *item)
{
	if(!item)
		return;
	g_object_unref(item->icon);
	g_object_unref(item->label);
	g_object_unref(item->item);
	gtk_widget_destroy(item->item);

	g_free(item);
}

static gpointer toggle_power_sync(gpointer data)
{
	struct technology *tech = data;
	GtkWidget *pw = tech->settings->power_switch;
	gboolean state = gtk_switch_get_active(GTK_SWITCH(pw));
	technology_set_property(tech, "Powered", g_variant_new("b", state));
	return NULL;
}

static gboolean toggle_power(GtkSwitch *widget, GParamSpec *pspec,
                             gpointer user_data)
{
	g_thread_new("toggle_power", toggle_power_sync, user_data);
	return TRUE;
}

static void update_status(struct technology *tech)
{
	struct technology_settings *item;
	gboolean connected, powered, tethering;
	const gchar *name;

	if(tech->type == CONNECTION_TYPE_VPN) {
		vpn_update_status(tech);
		return;
	}

	item = tech->settings;
	connected = technology_get_property_bool(tech, "Connected");
	powered = technology_get_property_bool(tech, "Powered");
	tethering = technology_get_property_bool(tech, "Tethering");
	name = technology_get_property_string(tech, "Name");
	gtk_label_set_text(GTK_LABEL(item->title), name);

	if(connected) {
		gtk_label_set_text(GTK_LABEL(item->status), _("Connected"));
		if(tech->type == CONNECTION_TYPE_ETHERNET)
			gtk_image_set_from_icon_name(GTK_IMAGE(item->icon),
						     "network-wired",
						     GTK_ICON_SIZE_DIALOG);
		return;
	}

	if(tech->type == CONNECTION_TYPE_ETHERNET)
		gtk_image_set_from_icon_name(GTK_IMAGE(item->icon),
					     "network-wired-disconnected",
					     GTK_ICON_SIZE_DIALOG);
	if(powered) {
		if(tethering)
			gtk_label_set_text(GTK_LABEL(item->status),
					   _("Tethering"));
		else
			gtk_label_set_text(GTK_LABEL(item->status),
					   _("Not connected"));
		gtk_widget_show(item->buttons);
		gtk_widget_show(item->contents);
	} else {
		gtk_label_set_text(GTK_LABEL(item->status),
				   _("Disabled"));
		gtk_widget_hide(item->buttons);
		gtk_widget_hide(item->contents);
	}
}

static void update_power(struct technology *tech)
{
	struct technology_settings *item = tech->settings;

	gboolean powered = technology_get_property_bool(tech, "Powered");
	g_signal_handler_block(G_OBJECT(item->power_switch), item->powersig);
	gtk_switch_set_active(GTK_SWITCH(item->power_switch), powered);
	g_signal_handler_unblock(G_OBJECT(item->power_switch), item->powersig);
	update_status(tech);
}

static void handle_proxy_signal(GDBusProxy *proxy, gchar *sender,
                                gchar *signal, GVariant *parameters,
                                gpointer user_data)
{
	struct technology *tech = user_data;
	if(!strcmp(signal, "PropertyChanged")) {
		GVariant *name_v, *value_v, *value;
		gchar *name;
		name_v = g_variant_get_child_value(parameters, 0);
		value_v = g_variant_get_child_value(parameters, 1);
		value = g_variant_get_child_value(value_v, 0);
		name = g_variant_dup_string(name_v, NULL);
		g_hash_table_replace(tech->settings->properties, name, value);
		technology_property_changed(tech, name);

		g_variant_unref(name_v);
		g_variant_unref(value_v);
	}
}

static void update_service_separator(GtkListBoxRow *row, GtkListBoxRow *before,
                                     gpointer user_data)
{
	GtkWidget *cur;
	if(!before) {
		gtk_list_box_row_set_header(row, NULL);
		return;
	}
	cur = gtk_list_box_row_get_header(row);
	if(!cur) {
		cur = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
		gtk_widget_show(cur);
		gtk_list_box_row_set_header(row, cur);
	}
}

struct peer_row {
	GtkWidget *row;
	GtkWidget *name;
	GtkWidget *state;
	GtkWidget *settings;
	gchar *path;
	gchar *state_name;
	gchar *local_ip;
	gchar *remote_ip;
};

static gboolean peer_is_connected(const gchar *state)
{
	return state && (!strcmp(state, "ready") ||
	                 !strcmp(state, "association") ||
	                 !strcmp(state, "configuration") ||
	                 !strcmp(state, "disconnect"));
}

static void peer_toggle_connection(struct technology *tech);

static void connect_button_cb(GtkButton *widget, gpointer user_data)
{
	struct technology *tech = user_data;
	if(tech->settings->selected_peer) {
		peer_toggle_connection(tech);
		return;
	}
	if(tech->settings->selected)
		service_toggle_connection(tech->settings->selected);
}

static void tether_button_cb(GtkButton *widget, gpointer user_data)
{
	struct technology *tech = user_data;
	gboolean state = technology_get_property_bool(tech, "Tethering");
	if(tech->type != CONNECTION_TYPE_WIRELESS || state) {
		technology_set_property(tech, "Tethering",
		                        g_variant_new("b", !state));
	} else
		technology_wireless_tether(tech);
}

static void update_tethering(struct technology *tech)
{

	gboolean state = technology_get_property_bool(tech, "Tethering");
	GtkButton *button = GTK_BUTTON(tech->settings->tethering);
	if(state)
		gtk_button_set_label(button, _("Disable _tethering"));
	else
		gtk_button_set_label(button, _("Enable _tethering"));
}

static void update_connect_button(struct technology *tech)
{
	struct technology_settings *item;
	const gchar *button_state;
	gchar *state;

	item = tech->settings;

	if(item->selected_peer) {
		gtk_widget_set_sensitive(item->connect_button, TRUE);
		gtk_widget_set_can_focus(item->connect_button, TRUE);
		if(peer_is_connected(item->selected_peer->state_name))
			button_state = _("Dis_connect");
		else
			button_state = _("_Connect");
		gtk_button_set_label(GTK_BUTTON(item->connect_button),
		                     button_state);
		return;
	}

	if(!item->selected) {
		if(!shutting_down)
			gtk_widget_set_sensitive(item->connect_button, FALSE);
		gtk_widget_set_can_focus(item->connect_button, FALSE);
		return;
	}

	state = service_get_property_string_raw(item->selected, "State", NULL);

	gtk_widget_set_sensitive(item->connect_button, TRUE);
	gtk_widget_set_can_focus(item->connect_button, TRUE);
	if(!strcmp(state, "idle") || !strcmp(state, "disconnect"))
		button_state = _("_Connect");
	else if(!strcmp(state, "failure"))
		button_state = _("Re_connect");
	else
		button_state = _("Dis_connect");
	gtk_button_set_label(GTK_BUTTON(item->connect_button), button_state);

	g_free(state);
}

static void service_selected(GtkListBox *box, GtkListBoxRow *row,
                             gpointer user_data)
{
	struct technology *tech = user_data;
	struct service *serv = NULL;
	struct peer_row *peer = NULL;

	if(row) {
		serv = g_object_get_data(G_OBJECT(row), "service");
		peer = g_object_get_data(G_OBJECT(row), "peer");
	}
	tech->settings->selected = serv;
	tech->settings->selected_peer = peer;
	update_connect_button(tech);
}

void service_evented(GtkWidget *widget, GdkEvent *event, gpointer user_data)
{
	if(event->type == GDK_2BUTTON_PRESS)
		connect_button_cb(NULL, user_data);
}

static const gchar *peer_state_text(const gchar *state)
{
	if(!state)
		return "";
	if(!strcmp(state, "idle"))
		return _("Idle");
	if(!strcmp(state, "failure"))
		return _("Failure");
	if(!strcmp(state, "association"))
		return _("Association");
	if(!strcmp(state, "configuration"))
		return _("Configuration");
	if(!strcmp(state, "ready"))
		return _("Connected");
	if(!strcmp(state, "disconnect"))
		return _("Disconnected");
	return state;
}

static void peer_update_labels(struct peer_row *peer)
{
	const gchar *state_text = peer_state_text(peer->state_name);
	gchar *text;

	if(peer->state_name && !strcmp(peer->state_name, "ready") &&
	   peer->remote_ip)
		text = g_strdup_printf("%s · %s", state_text, peer->remote_ip);
	else
		text = g_strdup(state_text);
	gtk_label_set_text(GTK_LABEL(peer->state), text);
	g_free(text);

	gtk_widget_set_visible(peer->settings,
	                       peer->state_name &&
	                       !strcmp(peer->state_name, "ready"));
}

static void peer_settings_cb(GtkButton *button, gpointer user_data)
{
	struct peer_row *peer = user_data;

	dialog_show_peer_info(gtk_label_get_text(GTK_LABEL(peer->name)),
	                      peer_state_text(peer->state_name),
	                      peer->local_ip, peer->remote_ip);
	(void)button;
}

static void peer_row_update(struct peer_row *peer, GVariant *properties)
{
	GVariantDict *dict;
	const gchar *name = NULL, *state = NULL;
	GVariant *ipv4_v;

	if(!properties)
		return;

	dict = g_variant_dict_new(properties);

	if(g_variant_dict_lookup(dict, "Name", "&s", &name))
		gtk_label_set_text(GTK_LABEL(peer->name), name);

	if(g_variant_dict_lookup(dict, "State", "&s", &state)) {
		g_free(peer->state_name);
		peer->state_name = g_strdup(state);
	}

	ipv4_v = g_variant_dict_lookup_value(dict, "IPv4",
	                                     G_VARIANT_TYPE_VARDICT);
	if(ipv4_v) {
		GVariantDict *ipv4 = g_variant_dict_new(ipv4_v);
		const gchar *local = NULL, *remote = NULL;

		g_free(peer->local_ip);
		peer->local_ip = NULL;
		g_free(peer->remote_ip);
		peer->remote_ip = NULL;

		if(g_variant_dict_lookup(ipv4, "Local", "&s", &local))
			peer->local_ip = g_strdup(local);
		if(g_variant_dict_lookup(ipv4, "Remote", "&s", &remote))
			peer->remote_ip = g_strdup(remote);

		g_variant_dict_unref(ipv4);
		g_variant_unref(ipv4_v);
	}

	peer_update_labels(peer);

	g_variant_dict_unref(dict);
}

static struct peer_row *peer_row_new(struct technology *tech, const gchar *path,
                                     GVariant *properties)
{
	struct peer_row *peer = g_malloc0(sizeof(*peer));
	GtkWidget *box, *icon;
	GtkStyleContext *context;

	box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	icon = gtk_image_new_from_icon_name("network-transmit-symbolic",
	                                    GTK_ICON_SIZE_MENU);
	peer->name = gtk_label_new(path);
	peer->state = gtk_label_new(NULL);
	peer->settings = gtk_button_new_from_icon_name(
		"preferences-system-symbolic", GTK_ICON_SIZE_MENU);
	peer->path = g_strdup(path);
	peer->row = gtk_list_box_row_new();

	gtk_widget_set_hexpand(peer->name, TRUE);
	gtk_widget_set_halign(peer->name, GTK_ALIGN_START);
	gtk_widget_set_halign(peer->state, GTK_ALIGN_END);
	gtk_button_set_relief(GTK_BUTTON(peer->settings), GTK_RELIEF_NONE);
	gtk_widget_set_valign(peer->settings, GTK_ALIGN_CENTER);
	gtk_widget_set_tooltip_text(peer->settings, _("P2P network settings"));
	gtk_widget_set_no_show_all(peer->settings, TRUE);
	style_add_context(peer->state);
	context = gtk_widget_get_style_context(peer->state);
	gtk_style_context_add_class(context, "dim-label");

	gtk_box_pack_start(GTK_BOX(box), icon, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), peer->name, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(box), peer->state, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), peer->settings, FALSE, FALSE, 0);

	gtk_container_add(GTK_CONTAINER(peer->row), box);
	style_set_margin(peer->row, MARGIN_SMALL);
	style_set_margin_start(box, MARGIN_MEDIUM);
	style_set_margin_end(box, MARGIN_MEDIUM);

	g_object_set_data(G_OBJECT(peer->row), "peer", peer);
	g_signal_connect(peer->settings, "clicked",
	                 G_CALLBACK(peer_settings_cb), peer);

	peer_row_update(peer, properties);

	gtk_widget_show_all(peer->row);
	gtk_list_box_insert(GTK_LIST_BOX(tech->settings->services),
	                    peer->row, -1);
	g_hash_table_insert(tech->settings->peers, g_strdup(path), peer);

	return peer;
}

static void peer_row_free(gpointer data)
{
	struct peer_row *peer = data;

	g_free(peer->path);
	g_free(peer->state_name);
	g_free(peer->local_ip);
	g_free(peer->remote_ip);
	g_free(peer);
}

static void peer_call_done(GObject *source, GAsyncResult *res,
                           gpointer user_data)
{
	GError *error = NULL;
	GVariant *reply;

	reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res,
	                                      &error);
	if(!reply) {
		g_debug("Peer D-Bus call failed: %s", error->message);
		g_error_free(error);
		return;
	}

	g_variant_unref(reply);
	(void)user_data;
}

static void peer_toggle_connection(struct technology *tech)
{
	struct peer_row *peer = tech->settings->selected_peer;
	GDBusConnection *connection;
	const gchar *method;

	if(!peer || !tech->settings->proxy)
		return;

	connection = g_dbus_proxy_get_connection(tech->settings->proxy);
	method = peer_is_connected(peer->state_name) ? "Disconnect" : "Connect";

	g_dbus_connection_call(connection, "net.connman", peer->path,
	                       "net.connman.Peer", method, NULL, NULL,
	                       G_DBUS_CALL_FLAGS_NONE, 120000, NULL,
	                       peer_call_done, NULL);
}

void technology_p2p_peer_update(struct technology *tech, const gchar *path,
                                GVariant *properties)
{
	struct peer_row *peer;

	if(!tech || tech->type != CONNECTION_TYPE_P2P)
		return;

	peer = g_hash_table_lookup(tech->settings->peers, path);
	if(peer) {
		peer_row_update(peer, properties);
		if(tech->settings->selected_peer == peer)
			update_connect_button(tech);
	} else
		peer_row_new(tech, path, properties);
}

void technology_p2p_peer_remove(struct technology *tech, const gchar *path)
{
	struct peer_row *peer;

	if(!tech || tech->type != CONNECTION_TYPE_P2P)
		return;

	peer = g_hash_table_lookup(tech->settings->peers, path);
	if(!peer)
		return;

	if(tech->settings->selected_peer == peer) {
		tech->settings->selected_peer = NULL;
		update_connect_button(tech);
	}

	gtk_widget_destroy(peer->row);
	g_hash_table_remove(tech->settings->peers, path);
}

void technology_p2p_peer_property_changed(struct technology *tech,
                                          const gchar *path,
                                          const gchar *name,
                                          GVariant *value)
{
	struct peer_row *peer;
	GVariantBuilder builder;
	GVariant *properties;

	if(!tech || tech->type != CONNECTION_TYPE_P2P)
		return;

	peer = g_hash_table_lookup(tech->settings->peers, path);
	if(!peer)
		return;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", name, value);
	properties = g_variant_builder_end(&builder);
	peer_row_update(peer, properties);
	g_variant_unref(properties);

	if(tech->settings->selected_peer == peer)
		update_connect_button(tech);
}

struct technology_settings *technology_create_settings(struct technology *tech,
                GVariant *properties, GDBusProxy *proxy)
{
	struct technology_settings *item = g_malloc(sizeof(*item));

	GVariantIter *iter;
	gchar *key;
	GVariant *value;
	GtkWidget *powerbox, *frame, *scrolled_window, *eventbox;

	item->technology = tech;
	item->properties = g_hash_table_new_full(g_str_hash, g_str_equal,
	                   g_free, (GDestroyNotify)g_variant_unref);
	item->peers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    peer_row_free);
	item->selected = NULL;
	item->selected_peer = NULL;

	iter = g_variant_iter_new(properties);
	while(g_variant_iter_loop(iter, "{sv}", &key, &value)) {
		gchar *hkey = g_strdup(key);
		g_variant_ref(value);
		g_hash_table_insert(item->properties, hkey, value);
	}
	g_variant_iter_free(iter);

	item->proxy = proxy;
	g_signal_connect(proxy, "g-signal", G_CALLBACK(handle_proxy_signal),
	                 tech);

	item->grid = gtk_grid_new();
	item->icon = gtk_image_new();
	item->title = gtk_label_new(NULL);
	item->status = gtk_label_new(NULL);
	item->power_switch = gtk_switch_new();
	item->contents = gtk_grid_new();
	item->services = gtk_list_box_new();
	item->buttons = gtk_grid_new();
	item->connect_button = gtk_button_new_with_mnemonic(_("_Connect"));
	item->filler = gtk_label_new(NULL);
	powerbox = gtk_grid_new();
	frame = gtk_frame_new(NULL);
	scrolled_window = gtk_scrolled_window_new(NULL, NULL);
	item->tethering = gtk_button_new_with_mnemonic(_("Enable _tethering"));
	eventbox = gtk_event_box_new();

	g_object_ref(item->grid);
	g_object_ref(item->icon);
	g_object_ref(item->title);
	g_object_ref(item->status);
	g_object_ref(item->power_switch);
	g_object_ref(item->contents);
	g_object_ref(item->services);
	g_object_ref(item->buttons);
	g_object_ref(item->connect_button);
	g_object_ref(item->filler);
	g_object_ref(item->tethering);

	item->powersig = g_signal_connect(item->power_switch, "notify::active",
	                                  G_CALLBACK(toggle_power), tech);
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(item->services),
	                                GTK_SELECTION_SINGLE);
	gtk_list_box_set_header_func(GTK_LIST_BOX(item->services),
	                             update_service_separator, NULL, NULL);
	g_signal_connect(item->services, "row-selected",
	                 G_CALLBACK(service_selected), tech);
	g_signal_connect(eventbox, "button-press-event",
	                 G_CALLBACK(service_evented), tech);
	g_signal_connect(item->connect_button, "clicked",
	                 G_CALLBACK(connect_button_cb), tech);
	g_signal_connect(item->tethering, "clicked",
	                 G_CALLBACK(tether_button_cb), tech);

	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_window),
				       GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

	style_set_margin_start(item->grid, MARGIN_LARGE);
	style_set_margin_end(item->grid, MARGIN_LARGE);
	style_set_margin_start(item->title, MARGIN_MEDIUM);
	style_set_margin_end(item->title, MARGIN_MEDIUM);
	style_add_context(item->title);
	gtk_style_context_add_class(gtk_widget_get_style_context(item->title),
	                            "cm-header-title");
	style_set_margin_start(item->status, MARGIN_MEDIUM);
	style_set_margin_end(item->status, MARGIN_MEDIUM);
	gtk_widget_set_margin_top(item->contents, MARGIN_LARGE);
	gtk_widget_set_margin_top(item->buttons, MARGIN_SMALL);

	gtk_widget_set_hexpand(item->title, TRUE);
	gtk_widget_set_hexpand(item->status, TRUE);
	gtk_widget_set_vexpand(powerbox, FALSE);
	gtk_widget_set_hexpand(item->contents, TRUE);
	gtk_widget_set_vexpand(item->contents, TRUE);
	gtk_widget_set_hexpand(item->services, TRUE);
	gtk_widget_set_vexpand(item->services, TRUE);
	gtk_widget_set_vexpand(scrolled_window, TRUE);
	gtk_widget_set_hexpand(item->filler, TRUE);
	gtk_widget_set_hexpand(item->buttons, TRUE);

	gtk_widget_set_halign(item->icon, GTK_ALIGN_START);
	gtk_widget_set_halign(item->title, GTK_ALIGN_START);
	gtk_widget_set_halign(item->status, GTK_ALIGN_START);
	gtk_widget_set_halign(item->power_switch, GTK_ALIGN_END);
	gtk_widget_set_valign(item->power_switch, GTK_ALIGN_START);
	gtk_widget_set_valign(powerbox, GTK_ALIGN_CENTER);
	gtk_widget_set_halign(powerbox, GTK_ALIGN_END);
	gtk_widget_set_valign(item->buttons, GTK_ALIGN_END);
	gtk_widget_set_halign(item->tethering, GTK_ALIGN_START);
	gtk_widget_set_halign(item->connect_button, GTK_ALIGN_END);

	gtk_grid_attach(GTK_GRID(powerbox), item->power_switch, 0, 0, 1, 1);
	gtk_container_add(GTK_CONTAINER(eventbox), item->services);
	gtk_container_add(GTK_CONTAINER(scrolled_window), eventbox);
	gtk_container_add(GTK_CONTAINER(frame), scrolled_window);
	gtk_grid_attach(GTK_GRID(item->contents), frame, 0, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(item->buttons), item->tethering, 0, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(item->buttons), item->filler, 1, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(item->buttons), item->connect_button,
	                2, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(item->grid), item->icon, 0, 0, 1, 2);
	gtk_grid_attach(GTK_GRID(item->grid), item->title,1, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(item->grid), item->status, 1, 1, 1, 1);
	gtk_grid_attach(GTK_GRID(item->grid), powerbox, 2, 0, 1, 2);
	gtk_grid_attach(GTK_GRID(item->grid), item->contents,0, 2, 3, 1);
	gtk_grid_attach(GTK_GRID(item->grid), item->buttons, 0, 3, 3, 1);

	gtk_widget_show_all(item->grid);

	if(tech->type == CONNECTION_TYPE_P2P)
		gtk_widget_hide(item->tethering);

	return item;
}

void free_technology_settings(struct technology_settings *item)
{
	if(!item)
		return;

	g_object_unref(item->icon);
	g_object_unref(item->title);
	g_object_unref(item->status);
	g_object_unref(item->filler);
	g_object_unref(item->tethering);
	g_object_unref(item->power_switch);
	g_object_unref(item->contents);
	g_object_unref(item->services);
	g_object_unref(item->buttons);
	g_object_unref(item->connect_button);
	g_object_unref(item->grid);
	gtk_widget_destroy(item->grid);

	g_object_unref(item->proxy);
	g_hash_table_unref(item->properties);
	g_hash_table_destroy(item->peers);

	g_free(item);
}

void technology_property_changed(struct technology *tech, const gchar *key)
{
	update_power(tech);
	update_status(tech);
	update_tethering(tech);
}

void technology_add_service(struct technology *tech, struct service *serv)
{
	gtk_container_add(GTK_CONTAINER(tech->settings->services), serv->item);
	g_hash_table_insert(tech->services, g_strdup(serv->path), serv);

	if(tech->type == CONNECTION_TYPE_VPN)
		vpn_update_status(tech);
}

void technology_service_updated(struct technology *tech, struct service *serv)
{
	if(tech->settings->selected == serv)
		update_connect_button(tech);

	if(tech->type == CONNECTION_TYPE_VPN)
		vpn_update_status(tech);
}

void technology_remove_service(struct technology *tech, const gchar *path)
{
	if(tech->settings->selected == g_hash_table_lookup(tech->services,
							   path)) {
		tech->settings->selected = NULL;
		update_connect_button(tech);
	}
	g_hash_table_remove(tech->services, path);

	if(tech->type == CONNECTION_TYPE_VPN)
		vpn_update_status(tech);
}

void technology_free(struct technology *item)
{
	if(!item)
		return;
	free_list_item(item->list_item);
	free_technology_settings(item->settings);
	g_hash_table_unref(item->services);
	g_free(item->path);
	if(item->type == CONNECTION_TYPE_WIRELESS)
		technology_wireless_free(item);
	else if(item->type == CONNECTION_TYPE_P2P)
		technology_p2p_free(item);
	g_free(item);
}

void technology_init(struct technology *tech, GVariant *properties_v,
                     GDBusProxy *proxy)
{
	GVariant *type_v;
	const gchar *type;
	GVariantDict *properties;

	properties = g_variant_dict_new(properties_v);
	type_v = g_variant_dict_lookup_value(properties, "Type", NULL);
	type = g_variant_get_string(type_v, NULL);
	g_variant_dict_unref(properties);

	tech->type = connection_type_from_string(type);
	tech->services = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                       g_free, NULL);
	tech->settings = technology_create_settings(tech, properties_v,
	                 proxy);
	tech->list_item = technology_create_item(tech);

	update_connect_button(tech);
	update_status(tech);
	update_power(tech);
	update_tethering(tech);

	g_variant_unref(type_v);
}

static void set_icons(struct technology *tech)
{
	const gchar *list_icon = "";
	const gchar *settings_icon = "";

	switch(tech->type) {
		case CONNECTION_TYPE_ETHERNET:
			list_icon = "network-wired-symbolic";
			settings_icon = "network-wired";
			break;
		case CONNECTION_TYPE_WIRELESS:
			list_icon = "network-wireless-symbolic";
			settings_icon = "network-wireless";
			break;
		case CONNECTION_TYPE_CELLULAR:
			list_icon = "network-cellular-connected-symbolic";
			settings_icon = "network-cellular-connected";
			break;
		case CONNECTION_TYPE_P2P:
			list_icon = "network-transmit-symbolic";
			settings_icon = "preferences-system-network";
			break;
		case CONNECTION_TYPE_VPN:
			list_icon = "network-vpn-symbolic";
			settings_icon = "network-vpn";
			break;
		case CONNECTION_TYPE_UNKNOWN:
		case CONNECTION_TYPE_COUNT:
			break;
	}

	gtk_image_set_from_icon_name(GTK_IMAGE(tech->list_item->icon),
				     list_icon, GTK_ICON_SIZE_LARGE_TOOLBAR);
	gtk_image_set_from_icon_name(GTK_IMAGE(tech->settings->icon),
	                             settings_icon, GTK_ICON_SIZE_DIALOG);

}

struct technology *technology_create(GDBusProxy *proxy, const gchar *path,
                                     GVariant *properties)
{
	struct technology *item;
	GVariantDict *properties_d;
	GVariant *type_v;
	enum connection_type type;

	properties_d = g_variant_dict_new(properties);
	type_v = g_variant_dict_lookup_value(properties_d, "Type", NULL);
	type = connection_type_from_string(g_variant_get_string(type_v, NULL));
	g_variant_unref(type_v);
	g_variant_dict_unref(properties_d);

	item = g_malloc(sizeof(*item));
	item->type = type;
	item->path = g_strdup(path);

	technology_init(item, properties, proxy);
	set_icons(item);
	if(type == CONNECTION_TYPE_WIRELESS)
		technology_wireless_init(item, properties, proxy);
	else if(type == CONNECTION_TYPE_P2P)
		technology_p2p_init(item, properties, proxy);

	/* XXX: hack to fix window width with variable text length */
	gtk_button_set_label(GTK_BUTTON(item->settings->connect_button),
			     _("Re_connect"));
	gtk_button_set_label(GTK_BUTTON(item->settings->connect_button),
			     _("Dis_connect"));
	gtk_button_set_label(GTK_BUTTON(item->settings->connect_button),
			     _("_Connect"));
	update_connect_button(item);

	return item;
}

GVariant *technology_get_property(struct technology *tech, const gchar *key)
{
	return g_hash_table_lookup(tech->settings->properties, key);
}

const gchar *technology_get_property_string(struct technology *tech,
					    const gchar *key)
{
	GVariant *value = technology_get_property(tech, key);
	if(value)
		return g_variant_get_string(value, NULL);
	return "";
}

gboolean technology_get_property_bool(struct technology *tech, const gchar *key)
{
	GVariant *value = technology_get_property(tech, key);
	if(value)
		return g_variant_get_boolean(value);
	return FALSE;
}

void technology_set_property(struct technology *tech, const gchar *key,
                             GVariant *value)
{
	GVariant *ret;
	GError *error = NULL;

	ret = g_dbus_proxy_call_sync(tech->settings->proxy, "SetProperty",
	                             g_variant_new("(sv)", key, value),
	                             G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
	if(error) {
		g_warning("failed to set technology property %s: %s",
		          key, error->message);
		if(!strcmp(key, "Tethering") &&
		   tech->type == CONNECTION_TYPE_ETHERNET &&
		   strstr(error->message, "NotSupported"))
			show_error(_("Failed to enable ethernet tethering."),
				   _("Ethernet tethering has to be manually allowed in /etc/connman/main.conf."));
		g_error_free(error);
		return;
	}
	g_variant_unref(ret);
}
