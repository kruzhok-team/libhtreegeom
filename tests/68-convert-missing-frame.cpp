/* -----------------------------------------------------------------------------
 * The Cyberiada Hierarchical Tree Geometry library implemention
 *
 * The conversion test: an edge end whose frame node has no geometry keeps
 * its stored point across a format round trip (it must not be destroyed)
 *
 * Copyright (C) 2026 Alexey Fedoseev <aleksey@fedoseev.net>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see https://www.gnu.org/licenses/
 * ----------------------------------------------------------------------------- */

#include <stdio.h>
#include "htgeom.h"

static void print_point(const char* label, const HTreePoint* p)
{
	if (p) {
		printf("%s: (%g; %g)\n", label, p->x, p->y);
	} else {
		printf("%s: destroyed\n", label);
	}
}

int main()
{
	/* A comment subject link to a transition between label-only states: the
	   edge's target frame node (the transition's source state) carries no
	   geometry. Its stored points must survive the format round trip the
	   editor runs on save and on every undo snapshot - the old monolithic
	   "both ends or drop all" conversion destroyed them (polygon P-11/P-12).
	   The framed source end round-trips exactly; the frameless target end
	   keeps its stored value verbatim. */
	HTDocument* doc = htree_new_document(coordAbsolute, coordAbsolute, coordAbsolute, edgeNone);
	HTree* tree = htree_new_tree();
	htree_add_tree(doc, tree);
	HTreeNode* sm = htree_new_node(htTree, "sm");
	htree_node_set_rect(sm, 0, 0, 1000, 600);
	htree_add_node(tree, sm);
	HTreeNode* cmt = htree_new_node(htSimpleNode, "cmt");   /* has geometry */
	htree_node_set_rect(cmt, 100, 100, 200, 100);
	htree_add_child_node(sm, cmt);
	HTreeNode* tgt = htree_new_node(htSimpleNode, "tgt");   /* NO geometry */
	htree_add_child_node(sm, tgt);

	HTreeEdge* edge = htree_new_edge("e-cmt-tgt", "cmt", "tgt");
	edge->type = htEdgeLink;   /* a comment subject link: its endpoints are kept */
	htree_edge_set_points(edge, 150, 150, 40, 0);
	edge->source = htree_find_node_by_id(tree->nodes, "cmt");
	edge->target = htree_find_node_by_id(tree->nodes, "tgt");
	htree_add_edge(tree, edge);

	printf("=== built (absolute) ===\n");
	print_point("source point", edge->source_point);
	print_point("target point", edge->target_point);

	/* save direction: to a stored (relative) format */
	printf("to format: %d\n",
		   htree_convert_document_geometry(doc, coordLeftTop, coordLocalCenter,
										   coordLocalCenter, edgeNone));
	print_point("source point", edge->source_point);
	print_point("target point", edge->target_point);

	/* load direction: back to absolute */
	printf("to absolute: %d\n",
		   htree_convert_document_geometry(doc, coordAbsolute, coordAbsolute,
										   coordAbsolute, edgeNone));
	print_point("source point", edge->source_point);
	print_point("target point", edge->target_point);

	htree_destroy_document(doc);
	return 0;
}
