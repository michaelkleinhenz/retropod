/* Reads games.yaml and systems.yaml. GPL-2.0-or-later */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <yaml.h>
#include "library.h"

static bool open_doc(const char *path, yaml_document_t *doc, char *error, int size)
{
	yaml_parser_t p;
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(error, size, "There is no games.yaml on the card."); return false; }
	yaml_parser_initialize(&p);
	yaml_parser_set_input_file(&p, f);
	bool ok = yaml_parser_load(&p, doc);
	if (!ok) snprintf(error, size, "games.yaml, line %d: %s.", (int)(p.context ? p.context_mark.line : p.problem_mark.line) + 1, p.problem ? p.problem : "not valid YAML");
	yaml_parser_delete(&p);
	fclose(f);
	return ok;
}

static yaml_node_t *get(yaml_document_t *d, yaml_node_t *map, const char *key)
{
	if (!map || map->type != YAML_MAPPING_NODE) return 0;
	for (yaml_node_pair_t *p = map->data.mapping.pairs.start; p < map->data.mapping.pairs.top; p++) {
		yaml_node_t *k = yaml_document_get_node(d, p->key);
		if (k && k->type == YAML_SCALAR_NODE && !strcasecmp((char *)k->data.scalar.value, key)) return yaml_document_get_node(d, p->value);
	}
	return 0;
}

static char *trimmed(yaml_node_t *n)
{
	if (!n || n->type != YAML_SCALAR_NODE) return strdup("");
	char *s = (char *)n->data.scalar.value;
	while (isspace((unsigned char)*s)) s++;
	s = strdup(s);
	for (char *e = s + strlen(s); e > s && isspace((unsigned char)e[-1]);) *--e = 0;
	return s;
}
static char *str(yaml_document_t *d, yaml_node_t *m, const char *key) { return trimmed(get(d, m, key)); }

static char *path(yaml_document_t *d, yaml_node_t *m, const char *key, const char *dir)
{
	char *s = str(d, m, key), *r;
	for (char *p = s; *p; p++) if (*p == '\\') *p = '/';	/* written on Windows */
	if (!*s || *s == '/') return s;
	if (!strncmp(s, "./", 2)) memmove(s, s + 2, strlen(s) - 1);
	r = malloc(strlen(dir) + strlen(s) + 2);
	sprintf(r, "%s/%s", dir, s);
	free(s);
	return r;
}

int library_load(const char *dir, game_t **games, char *error, int size)
{
	yaml_document_t d; char file[512]; int n = 0;
	snprintf(file, sizeof(file), "%s/games.yaml", dir);
	if (!open_doc(file, &d, error, size)) return -1;
	yaml_node_t *root = yaml_document_get_root_node(&d), *list = root;
	if (root && root->type == YAML_MAPPING_NODE) list = get(&d, root, "games");
	if (!list || list->type != YAML_SEQUENCE_NODE) {
		bool empty = !root || (list && list->type == YAML_SCALAR_NODE && !list->data.scalar.length);
		yaml_document_delete(&d);
		if (empty) return 0;
		snprintf(error, size, "games.yaml has no list of games. Start it with \"games:\" and one \"- title:\" per game.");
		return -1;
	}
	int count = list->data.sequence.items.top - list->data.sequence.items.start;
	*games = calloc(count ? count : 1, sizeof(game_t));
	for (yaml_node_item_t *i = list->data.sequence.items.start; i < list->data.sequence.items.top; i++) {
		yaml_node_t *m = yaml_document_get_node(&d, *i);
		if (!m || m->type != YAML_MAPPING_NODE) continue;
		game_t *g = &(*games)[n++];
		g->title = str(&d, m, "title"); g->publisher = str(&d, m, "publisher"); g->year = str(&d, m, "year");
		g->description = str(&d, m, "description"); g->type = str(&d, m, "type");
		g->logo = path(&d, m, "logo", dir); g->box = path(&d, m, "box", dir);
		g->screenshot = path(&d, m, "screenshot", dir); g->rom = path(&d, m, "rom", dir);
		size_t len = strlen(g->rom);	/* a PICO-8 cartridge is a picture of itself */
		if (!*g->box && len > 4 && !strcasecmp(g->rom + len - 4, ".png")) { free(g->box); g->box = strdup(g->rom); }
		if (!*g->title) { char *s = strrchr(g->rom, '/'); free(g->title); g->title = strdup(s ? s + 1 : "Untitled"); }
	}
	yaml_document_delete(&d);
	return n;
}

static system_t systems[64];
static int nsystems;

void systems_load(const char *file)
{
	yaml_document_t d; char error[200];
	if (!open_doc(file, &d, error, sizeof(error))) return;
	yaml_node_t *l = get(&d, yaml_document_get_root_node(&d), "systems");
	if (l && l->type == YAML_SEQUENCE_NODE)
		for (yaml_node_item_t *i = l->data.sequence.items.start; i < l->data.sequence.items.top && nsystems < 64; i++) {
			yaml_node_t *m = yaml_document_get_node(&d, *i), *a = get(&d, m, "aliases"), *o = get(&d, m, "options"), *b = get(&d, m, "buttons");
			system_t *s = &systems[nsystems];
			s->type = str(&d, m, "type"); s->core = str(&d, m, "core");
			if (!*s->type || !*s->core) continue;
			nsystems++;
			if (a && a->type == YAML_SEQUENCE_NODE)
				for (yaml_node_item_t *k = a->data.sequence.items.start; k < a->data.sequence.items.top && s->naliases < 8; k++)
					s->aliases[s->naliases++] = trimmed(yaml_document_get_node(&d, *k));
			if (b && b->type == YAML_MAPPING_NODE) {	/* "retropod_buttons=A:Y,B:B", an option for the player itself */
				char list[300] = "retropod_buttons=";
				for (yaml_node_pair_t *p = b->data.mapping.pairs.start; p < b->data.mapping.pairs.top; p++) {
					char *k = trimmed(yaml_document_get_node(&d, p->key)), *v = trimmed(yaml_document_get_node(&d, p->value));
					size_t n = strlen(list); snprintf(list + n, sizeof(list) - n, "%s:%s,", k, v); free(k); free(v);
				}
				s->buttons = strdup(list);
			}
			if (o && o->type == YAML_MAPPING_NODE)
				for (yaml_node_pair_t *p = o->data.mapping.pairs.start; p < o->data.mapping.pairs.top && s->noptions < 24; p++) {
					char *k = trimmed(yaml_document_get_node(&d, p->key)), *v = trimmed(yaml_document_get_node(&d, p->value));
					char *kv = malloc(strlen(k) + strlen(v) + 2);
					sprintf(kv, "%s=%s", k, v); free(k); free(v);
					s->options[s->noptions++] = kv;
				}
		}
	yaml_document_delete(&d);
}

const system_t *system_find(const char *type)
{
	for (int i = 0; i < nsystems; i++) {
		if (!strcasecmp(systems[i].type, type)) return &systems[i];
		for (int a = 0; a < systems[i].naliases; a++) if (!strcasecmp(systems[i].aliases[a], type)) return &systems[i];
	}
	return 0;
}
