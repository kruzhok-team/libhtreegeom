/* -----------------------------------------------------------------------------
 * The Cyberiada Hierarchical Tree Geometry library implemention
 *
 * The the hierarchiceal tree geometry library
 *
 * Copyright (C) 2024-2025 Alexey Fedoseev <aleksey@fedoseev.net>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see https://www.gnu.org/licenses/
 *
 * ----------------------------------------------------------------------------- */

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

#include "homog2d.hpp"

#include "htgeom.h"
#include "htgeom_types.h"
#include "htgeom_internal.h"

#ifdef __DEBUG__
#define DEBUG      std::cerr  
#else
#define DEBUG
#endif

/* -----------------------------------------------------------------------------
 * Geometry conversions: lib to homog2d and back
 * ----------------------------------------------------------------------------- */

static h2d::Point2dD htree_point_to_homog(const HTreePoint* point)
{
	if (point) {
		return h2d::Point2dD(point->x, point->y);
	}
	return h2d::Point2dD();
}

static int homog_point_to_htree(const h2d::Point2dD& hgpoint, HTreePoint& point)
{
	point.x = hgpoint.getX();
//	if (point.x != 0.0 && abs(point.x) < HTREE_COORD_EPS) point.x = 0.0;
	point.y = hgpoint.getY();
//	if (point.y != 0.0 && abs(point.y) < HTREE_COORD_EPS) point.y = 0.0;
	return HTREE_OK;
}

static h2d::FRectD htree_rect_to_homog(const HTreeRect* rect)
{
	if (rect) {
		/* homog2d's FRect throws on a zero-width or zero-height rect (a
		   border connection point, a collapsed node); widen a degenerate
		   side by HTREE_COORD_EPS so the rect stays valid for the bounds */
		double w = std::fabs(rect->width)  > HTREE_COORD_EPS ? rect->width  : HTREE_COORD_EPS;
		double h = std::fabs(rect->height) > HTREE_COORD_EPS ? rect->height : HTREE_COORD_EPS;
		return h2d::FRectD(rect->x, rect->y, rect->x + w, rect->y + h);
	}
	return h2d::FRectD();
}

/* a comment node stays in the tree (its rect still projects its subject link)
   but is excluded from the state-machine / parent border bounds, like the meta
   node - so a comment may sit outside the border without growing it */
int htree_node_is_comment(const HTreeNode* node)
{
	return node && node->type == htComment;
}

static int htree_get_nodes_collections(const HTreeNode* nodes,
									   std::vector<h2d::Point2dD>& points,
									   std::vector<h2d::FRectD>& rects,
									   int skip_comments)
{
	if (!nodes) {
		return HTREE_BAD_PARAMETER;
	}
	for (const HTreeNode* node = nodes; node; node = node->next) {
		if (!(skip_comments && htree_node_is_comment(node))) {
			if (node->point) {
				points.push_back(htree_point_to_homog(node->point));
			}
			if (node->rect) {
				rects.push_back(htree_rect_to_homog(node->rect));
			}
		}
		if (node->children) {
			int res = htree_get_nodes_collections(node->children, points, rects, skip_comments);
			if (res != HTREE_OK) {
				return res;
			}
		}
	}
	return HTREE_OK;
}

static int htree_get_edges_collections(const HTreeEdge* edges,
									   std::vector<h2d::Point2dD>& points,
									   std::vector<h2d::FRectD>& rects,
									   int skip_comments)
{
	if (edges) {
		for (const HTreeEdge* edge = edges; edge; edge = edge->next) {
			if (!edge->source || !edge->target) continue;
			/* a comment's subject link must not drag the border toward the comment */
			if (skip_comments && (htree_node_is_comment(edge->source) ||
								  htree_node_is_comment(edge->target))) continue;
			if (edge->polyline) {
				HTreePoint source, target;

				if (edge->source_point) {
					source = *(edge->source_point);
				} else if (edge->source->rect) {
					HTreePoint* center = htree_rect_center_point(edge->source->rect, coordAbsolute);
					source = *center;
					htree_destroy_point(center);
				} else if (edge->source->point) {
					source = *(edge->source->point);
				} else {
					continue;
				}

				if (edge->target_point) {
					target = *(edge->target_point);
				} else if (edge->target->rect) {
					HTreePoint* center = htree_rect_center_point(edge->target->rect, coordAbsolute);
					target = *center;
					htree_destroy_point(center);
				} else if (edge->target->point) {
					target = *(edge->target->point);
				} else {
					continue;
				}
				
				/* push the plain points: an open polyline cannot carry
				   coinciding loop ends and single-vertex chains */
				points.push_back(htree_point_to_homog(&source));
				for (const HTreePolyline* pl = edge->polyline; pl; pl = pl->next) {
					points.push_back(htree_point_to_homog(&(pl->point)));
				}
				points.push_back(htree_point_to_homog(&target));
			}
			if (edge->label_point) {
				points.push_back(htree_point_to_homog(edge->label_point));
			}
			if (edge->label_rect) {
				rects.push_back(htree_rect_to_homog(edge->label_rect));
			}
		}
	}

	return HTREE_OK;
}

static int htree_get_tree_collections(const HTree* tree,
									  std::vector<h2d::Point2dD>& points,
									  std::vector<h2d::FRectD>& rects)
{
	if (!tree) {
		return HTREE_BAD_PARAMETER;
	}

	/* the explicit SM border: the tree bounding rect equals the border rect */
	if (tree->nodes && !tree->nodes->next &&
		tree->nodes->type == htTree && tree->nodes->rect) {
		rects.push_back(htree_rect_to_homog(tree->nodes->rect));
		return HTREE_OK;
	}

	if (tree->nodes) {
		/* the whole-document / export bound keeps comments */
		int res = htree_get_nodes_collections(tree->nodes, points, rects, 0);
		if (res != HTREE_OK) {
			return res;
		}
	}

	return htree_get_edges_collections(tree->edges, points, rects, 0);
}

static int htree_get_collections(const HTree* trees,
								 std::vector<h2d::Point2dD>& points,
								 std::vector<h2d::FRectD>& rects)
{
	if (!trees) {
		return HTREE_BAD_PARAMETER;
	}

	points.clear();
	rects.clear();
	
	for (const HTree* tree = trees; tree; tree = tree->next) {
		int res = htree_get_tree_collections(tree, points, rects);
		if (res != HTREE_OK) return res;
	}

	return HTREE_OK;
}

/* -----------------------------------------------------------------------------
 * Base geometry transformations
 * ----------------------------------------------------------------------------- */

/*static int htree_extend_rect_point(HTreeRect** result, double x, double y)
{
	double delta;
	if (!result) {
		return HTREE_BAD_PARAMETER;
	}
	if (!*result) {
		*result = htree_new_rect();
	}
	HTreeRect* rect = *result;
	if (htree_empty_rect(rect)) {
		rect->x = x;
		rect->y = y;
		return HTREE_OK;
	}
	if (x < rect->x) {
		delta = rect->x - x;
		rect->width += delta;
		rect->x -= delta;
	}
	if (x > rect->x + rect->width) {
		delta = x - rect->x - rect->width;
		rect->width += delta;
	}
	if (y < rect->y) {
		delta = rect->y - y;
		rect->height += delta;
		rect->y -= delta;
	}
	if (y > rect->y + rect->height) {
		delta = y - rect->y - rect->height;
		rect->height += delta;
	}
	return HTREE_OK;	
}

static int htree_extend_rect_polyline(HTreeRect** result, HTreePolyline* polyline)
{
	double delta;
	if (!result || !polyline) {
		return HTREE_BAD_PARAMETER;
	}
	for (HTreePolyline* pl = polyline; pl; pl = pl->next) {
		htree_extend_rect_point(result, pl->point.x, pl->point.y);
	}
	return HTREE_OK;
}

static int htree_extend_rect(HTreeRect** result, HTreeRect* src)
{
	double delta;
	if (!result || !src) {
		return HTREE_BAD_PARAMETER;
	}
	htree_extend_rect_point(result, src->x, src->y);
	htree_extend_rect_point(result, src->x + src->width, src->y + src->height);	
	return HTREE_OK;	
	}*/

/* -----------------------------------------------------------------------------
 * Geometry transformations implementation: format to absolute
 * ----------------------------------------------------------------------------- */

static int htree_convert_point_geometry_to_absolute(HTreePoint* point,
													const HTreePoint* parent,
													HTCoordFormat format)
{
	if (!point) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}
	point->x += parent->x;
	point->y += parent->y;
	return HTREE_OK;
}

static int htree_convert_point_geometry_to_absolute(HTreePoint* point,
													const HTreeRect* parent,
													HTCoordFormat format)
{
	if (!point) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}
	if (format == coordLeftTop) {
		point->x += parent->x;
		point->y += parent->y;
	} else {
		// format == coordLocalCenter
		point->x += parent->x + parent->width / 2.0;
		point->y += parent->y + parent->height / 2.0;
	}
	return HTREE_OK;
}

static int htree_convert_rect_geometry_to_absolute(HTreeRect* rect,
												   const HTreeRect* parent,
												   HTCoordFormat format)
{
	if (!rect) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}
	if (format == coordLeftTop) {
		rect->x += parent->x;
		rect->y += parent->y;		
	} else {
		// format == coordLocalCenter
		rect->x += parent->x + parent->width / 2.0 - rect->width / 2.0;
		rect->y += parent->y + parent->height / 2.0 - rect->height / 2.0;
	}
	return HTREE_OK;
}

static int htree_convert_rect_geometry_to_absolute(HTreeRect* rect,
												   const HTreePoint* parent,
												   HTCoordFormat format)
{
	if (!rect) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}
	if (format == coordLeftTop) {
		rect->x += parent->x;
		rect->y += parent->y;
	} else {
		/* coordLocalCenter: the rect centre relative to the point, like the
		   centre relative to the centre of a rect parent */
		rect->x += parent->x - rect->width / 2.0;
		rect->y += parent->y - rect->height / 2.0;
	}
	return HTREE_OK;
}

/*
static int htree_build_nodes_bounding_rect(HTreeNode* nodes,
										   HTreeRect** result)
{
	if (!nodes || !result) {
		return HTREE_BAD_PARAMETER;
	}
	for (HTreeNode* node = nodes; node; node = node->next) {
		if (node->point) {
			htree_extend_rect_point(result, node->point->x, node->point->y);
		}
		if (node->rect) {
			htree_extend_rect(result, node->rect);
		}
		if (node->children) {
			int res = htree_build_nodes_bounding_rect(node->children, result);
			if (res != HTREE_OK) {
				return res;
			}
		}
	}
	return HTREE_OK;	
}

static int htree_build_edges_bounding_rect(HTreeEdge* edges,
										   HTreeRect** result)
{
	if (!edges || !result) {
		return HTREE_BAD_PARAMETER;
	}
	while (edges) {
		if (edges->polyline) {
			htree_extend_rect_polyline(result, edges->polyline);
		}
		edges = edges->next;
	}
	return HTREE_OK;	
}*/

static int htree_construct_bounding_rect(std::vector<h2d::Point2dD>& points,
										 std::vector<h2d::FRectD>& rects,
										 HTreeRect** result)
{
	/* a manual min/max fold: h2d::getBB throws on degenerate
	   (single-point or collinear) collections */
	bool found = false;
	double min_x = 0.0, min_y = 0.0, max_x = 0.0, max_y = 0.0;

	if (!result) {
		return HTREE_BAD_PARAMETER;
	}

	auto add_point = [&](double x, double y) {
		if (!found) {
			min_x = max_x = x;
			min_y = max_y = y;
			found = true;
		} else {
			if (x < min_x) min_x = x;
			if (x > max_x) max_x = x;
			if (y < min_y) min_y = y;
			if (y > max_y) max_y = y;
		}
	};

	for (const h2d::Point2dD& p : points) {
		add_point(p.getX(), p.getY());
	}
	for (const h2d::FRectD& r : rects) {
		auto pts = r.getPts();
		add_point(pts.first.getX(), pts.first.getY());
		add_point(pts.second.getX(), pts.second.getY());
	}

	if (!*result) {
		*result = htree_new_rect();
	}
	if (found) {
		(*result)->x = min_x;
		(*result)->y = min_y;
		(*result)->width = max_x - min_x;
		(*result)->height = max_y - min_y;
	} else {
		// empty bounding rect
		htree_init_rect(*result);
	}

	return HTREE_OK;
}

/* The bounding rect of one tree: its nodes (the comments optional) and the
   geometry of its resolved edges */
int htree_tree_bounding_rect(const HTree* tree, int skip_comments, HTreeRect** result)
{
	std::vector<h2d::Point2dD> points;
	std::vector<h2d::FRectD> rects;
	int res;

	if (!tree || !result) {
		return HTREE_BAD_PARAMETER;
	}
	if (tree->nodes) {
		res = htree_get_nodes_collections(tree->nodes, points, rects, skip_comments);
		if (res != HTREE_OK) {
			return res;
		}
	}
	res = htree_get_edges_collections(tree->edges, points, rects, skip_comments);
	if (res != HTREE_OK) {
		return res;
	}
	return htree_construct_bounding_rect(points, rects, result);
}

int htree_build_bounding_rect(HTDocument* doc, HTreeRect** result)
{
	int res;
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}

	std::vector<h2d::Point2dD> points;
	std::vector<h2d::FRectD> rects;
	
	res = htree_get_collections(doc->trees, points, rects);
	if (res != HTREE_OK) return res;

	res = htree_construct_bounding_rect(points, rects, result);

	return res;
}

int htree_check_geometry(const HTDocument* doc)
{
	int res = HTREE_OK;

	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}

	HTDocument* copy = htree_copy_document(doc);
	if (!copy) {
		return HTREE_BAD_PARAMETER;
	}
	res = htree_convert_document_geometry(copy, coordAbsolute, coordAbsolute,
										  coordAbsolute, edgeBorder);
	if (res != HTREE_OK) {
		htree_destroy_document(copy);
		return res;
	}

	for (HTree* tree = copy->trees; tree; tree = tree->next) {
		/* only the trees with the explicit SM border are constrained */
		if (!(tree->nodes && !tree->nodes->next &&
			  tree->nodes->type == htTree && tree->nodes->rect)) {
			continue;
		}
		std::vector<h2d::Point2dD> points;
		std::vector<h2d::FRectD> rects;
		if (tree->nodes->children) {
			/* the border fit ignores comments: they may sit outside it */
			res = htree_get_nodes_collections(tree->nodes->children, points, rects, 1);
			if (res != HTREE_OK) {
				break;
			}
		}
		res = htree_get_edges_collections(tree->edges, points, rects, 1);
		if (res != HTREE_OK) {
			break;
		}

		HTreeRect* content = NULL;
		res = htree_construct_bounding_rect(points, rects, &content);
		if (res != HTREE_OK) {
			break;
		}
		if (content) {
			if (!htree_empty_rect(content)) {
				const HTreeRect* b = tree->nodes->rect;
				if (content->x < b->x - HTREE_RECT_EPS ||
					content->y < b->y - HTREE_RECT_EPS ||
					content->x + content->width > b->x + b->width + HTREE_RECT_EPS ||
					content->y + content->height > b->y + b->height + HTREE_RECT_EPS) {
					res = HTREE_GEOMETRY_INVALID;
				}
			}
			htree_destroy_rect(content);
		}
		if (res != HTREE_OK) {
			break;
		}
	}

	htree_destroy_document(copy);
	return res;
}

static int htree_convert_node_tree_geometry_to_absolute(HTreeNode* nodes,
														const HTreeRect* parent,
														HTCoordFormat format)
{
	if (!nodes || !parent) {
		return HTREE_BAD_PARAMETER;
	}

	for (HTreeNode* node = nodes; node; node = node->next) {
		if (node->point) {
			int res = htree_convert_point_geometry_to_absolute(node->point, parent, format);
			if (res != HTREE_OK) {
				return res;
			}
		}
		if (node->rect) {
			int res = htree_convert_rect_geometry_to_absolute(node->rect, parent, format);
			if (res != HTREE_OK) {
				return res;
			}
		}
		if (node->children) {
			const HTreeRect* next_parent;
			if (node->rect) {
				next_parent = node->rect;
			} else {
				next_parent = parent;
			}
			int res = htree_convert_node_tree_geometry_to_absolute(node->children, next_parent, format);
			if (res != HTREE_OK) {
				return res;
			}
		}
	}
	
	return HTREE_OK;
}

static int htree_convert_nodes_geometry_to_absolute(HTDocument* doc)
{
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}	
	if (doc->node_coord_format == coordAbsolute &&
		doc->edge_coord_format == coordAbsolute &&
		doc->edge_pl_coord_format == coordAbsolute) {
		return HTREE_OK;
	}

	/* the top level of a tree without a root rect is relative to the global
	   origin: the bounding rect is a summary of the content, not its frame */
	HTreeRect parent_rect;
	htree_init_rect(&parent_rect);
	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		if (!tree->nodes) {
			continue;
		}
		int res = htree_convert_node_tree_geometry_to_absolute(tree->nodes, &parent_rect, doc->node_coord_format);
		if (res != HTREE_OK) {
			return res;
		}
	}
	
	return HTREE_OK;
}

static int htree_convert_edges_geometry_to_absolute_points(HTDocument* doc)
{
	int res;

	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}

	if (doc->edge_coord_format == coordAbsolute && doc->edge_pl_coord_format == coordAbsolute) {
		return HTREE_OK;
	}
	
	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* edge = tree->edges; edge; edge = edge->next) {
			int both_ends = edge->source && (edge->source->rect || edge->source->point) &&
							edge->target && (edge->target->rect || edge->target->point);
			if (edge->type == htEdgeTransition && !both_ends) {
				/* A transition whose endpoint frame has no geometry: drop its
				   stored geometry so the layout reconstruct re-routes it. A
				   transition's routing is derived, so discarding it when an end
				   is unplaced is correct (the update-geometry / partial-geometry
				   pipeline depends on this). */
				if (edge->source_point) {
					htree_destroy_point(edge->source_point);
					edge->source_point = NULL;
				}
				if (edge->target_point) {
					htree_destroy_point(edge->target_point);
					edge->target_point = NULL;
				}
				if (edge->label_point) {
					htree_destroy_point(edge->label_point);
					edge->label_point = NULL;
				}
				if (edge->label_rect) {
					htree_destroy_rect(edge->label_rect);
					edge->label_rect = NULL;
				}
				if (edge->polyline) {
					htree_destroy_polyline(edge->polyline);
					edge->polyline = NULL;
				}
			} else {
				/* Each end is converted against its own frame node and an end
				   whose frame has no geometry keeps its stored point. A comment
				   link (htEdgeLink/htEdgeChunkLink) is a user-drawn attachment,
				   so it is never dropped: a link to a transition between
				   label-only states keeps its endpoints across save and every
				   undo snapshot (polygon P-11/P-12). The to-format pass is the
				   per-endpoint inverse, so an unconvertible point survives the
				   round trip in its stored (relative) form. */
				if (edge->source_point && edge->source &&
					(edge->source->rect || edge->source->point)) {
					if (edge->source->rect) {
						res = htree_convert_point_geometry_to_absolute(edge->source_point,
																	   edge->source->rect,
																	   doc->edge_coord_format);
					} else {
						res = htree_convert_point_geometry_to_absolute(edge->source_point,
																	   edge->source->point,
																	   doc->edge_coord_format);
					}
					if (res != HTREE_OK) {
						return res;
					}
				}
				if (edge->target_point && edge->target &&
					(edge->target->rect || edge->target->point)) {
					if (edge->target->rect) {
						res = htree_convert_point_geometry_to_absolute(edge->target_point,
																	   edge->target->rect,
																	   doc->edge_coord_format);
					} else {
						res = htree_convert_point_geometry_to_absolute(edge->target_point,
																	   edge->target->point,
																	   doc->edge_coord_format);
					}
					if (res != HTREE_OK) {
						return res;
					}
				}
				if (edge->polyline && edge->source &&
					(edge->source->rect || edge->source->point)) {
					for (HTreePolyline* pl = edge->polyline; pl; pl = pl->next) {
						if (edge->source->rect) {
							res = htree_convert_point_geometry_to_absolute(&(pl->point),
																		   edge->source->rect,
																		   doc->edge_pl_coord_format);
						} else {
							res = htree_convert_point_geometry_to_absolute(&(pl->point),
																		   edge->source->point,
																		   doc->edge_pl_coord_format);
						}
						if (res != HTREE_OK) {
							return res;
						}
					}
				}
			}
		}
	}

	return HTREE_OK;
}

/* Fill the missing edge ends with the node centers and project both
   ends onto the node borders */
int htree_choice_tip(const HTreeNode* n, const HTreePoint* toward, HTreePoint* tip)
{
	double hw, hh, cx, cy, dx, dy;
	if (!n || n->role != htRoleChoice || !n->rect) {
		return 0;
	}
	hw = n->rect->width / 2.0;
	hh = n->rect->height / 2.0;
	if (hw <= 0.0 || hh <= 0.0) {
		return 0;
	}
	cx = n->rect->x + hw;
	cy = n->rect->y + hh;
	dx = toward->x - cx;
	dy = toward->y - cy;
	/* the side the way out crosses, whatever the proportions of the rect
	   (EDIT-EDGE-4 of the editor) */
	if (std::fabs(dx) / hw >= std::fabs(dy) / hh) {
		tip->x = cx + (dx >= 0.0 ? hw : -hw);
		tip->y = cy;
	} else {
		tip->x = cx;
		tip->y = cy + (dy >= 0.0 ? hh : -hh);
	}
	return 1;
}

/* a transition end on a choice is the tip facing the other end */
static void htree_snap_choice_ends(HTreeEdge* edge, const HTreePoint* source_toward,
								   const HTreePoint* target_toward)
{
	HTreePoint tip;
	if (edge->source_point && htree_choice_tip(edge->source, source_toward, &tip)) {
		*edge->source_point = tip;
	}
	if (edge->target_point && htree_choice_tip(edge->target, target_toward, &tip)) {
		*edge->target_point = tip;
	}
}

int htree_project_edge_to_borders(HTreeEdge* edge, int tips)
{
	if (!edge->source_point) {
		if (edge->source->rect) {
			edge->source_point = htree_rect_center_point(edge->source->rect, coordAbsolute);
		} else {
			edge->source_point = htree_copy_point(edge->source->point);
		}
	}
	if (!edge->target_point) {
		if (edge->target->rect) {
			edge->target_point = htree_rect_center_point(edge->target->rect, coordAbsolute);
		} else {
			edge->target_point = htree_copy_point(edge->target->point);
		}
	}

	h2d::Point2dD from_point = htree_point_to_homog(edge->source_point);
	h2d::Point2dD to_point = htree_point_to_homog(edge->target_point);

	/* a segment cannot carry two identical points:
	   the degenerate ends keep their positions */
	bool project_source, project_target;
	h2d::Point2dD from_toward, to_toward;
	if (!edge->polyline) {
		from_toward = to_point;
		to_toward = from_point;
		project_source = project_target = (from_point != to_point);
	} else {
		h2d::Point2dD first_point = htree_point_to_homog(&(edge->polyline->point));
		HTreePolyline* pl = edge->polyline;
		while (pl->next) {
			pl = pl->next;
		}
		h2d::Point2dD last_point = htree_point_to_homog(&(pl->point));
		from_toward = first_point;
		to_toward = last_point;
		project_source = (from_point != first_point);
		project_target = (last_point != to_point);
	}

	if (project_source && edge->source->rect) {
		h2d::FRectD from_rect = htree_rect_to_homog(edge->source->rect);
		auto res = h2d::SegmentD(from_point, from_toward).intersects(from_rect);
		if (res() && res.get().size() >= 1) {
			homog_point_to_htree(res.get().front(), *edge->source_point);
		}
	}

	if (project_target && edge->target->rect) {
		h2d::FRectD to_rect = htree_rect_to_homog(edge->target->rect);
		auto res = h2d::SegmentD(to_toward, to_point).intersects(to_rect);
		if (res() && res.get().size() >= 1) {
			homog_point_to_htree(res.get().front(), *edge->target_point);
		}
	}

	if (tips) {
		HTreePoint source_toward, target_toward;
		homog_point_to_htree(from_toward, source_toward);
		homog_point_to_htree(to_toward, target_toward);
		htree_snap_choice_ends(edge, &source_toward, &target_toward);
	}

	return HTREE_OK;
}

static int htree_node_centre(const HTreeNode* n, HTreePoint* p)
{
	if (n->rect) {
		p->x = n->rect->x + n->rect->width / 2.0;
		p->y = n->rect->y + n->rect->height / 2.0;
		return 1;
	}
	if (n->point) {
		*p = *n->point;
		return 1;
	}
	return 0;
}

/* the border point of a node on the way from its centre toward p: a point
   node is its own end, a rect overlapping p keeps the centre */
static void htree_border_toward(const HTreeNode* n, const HTreePoint* toward, HTreePoint* result)
{
	htree_node_centre(n, result);
	if (!n->rect || (std::fabs(toward->x - result->x) < HTREE_COORD_EPS &&
					 std::fabs(toward->y - result->y) < HTREE_COORD_EPS)) {
		return;
	}
	if (n->role == htRoleChoice) {
		/* a choice is the rhombus inscribed in its rect: a link end lies anywhere on
		   its border, not only on its vertices; a point inside keeps the centre */
		double hw = n->rect->width / 2.0, hh = n->rect->height / 2.0;
		double dx = toward->x - result->x, dy = toward->y - result->y;
		double s = hw > 0.0 && hh > 0.0 ? std::fabs(dx) / hw + std::fabs(dy) / hh : 0.0;
		if (s > 1.0) {
			result->x += dx / s;
			result->y += dy / s;
		}
		return;
	}
	auto res = h2d::SegmentD(htree_point_to_homog(result), htree_point_to_homog(toward))
		.intersects(htree_rect_to_homog(n->rect));
	if (res() && res.get().size() >= 1) {
		homog_point_to_htree(res.get().front(), *result);
	}
}

#define HTREE_LINK_END_MARGIN 0.25   /* a link foot keeps this part of the end segments free */

static int htree_point_inside_rect(const HTreePoint* p, const HTreeRect* r)
{
	return p->x > r->x + HTREE_COORD_EPS && p->x < r->x + r->width - HTREE_COORD_EPS &&
		p->y > r->y + HTREE_COORD_EPS && p->y < r->y + r->height - HTREE_COORD_EPS;
}

/* a candidate foot at t of the segment a + t * d, when it lies within [lo, hi]
   and off the avoided rect */
static void htree_foot_candidate(const HTreePoint& a, double dx, double dy, double t,
								 double lo, double hi, const HTreePoint* p,
								 const HTreeRect* avoid, double* best, HTreePoint* result)
{
	HTreePoint q;
	double d;
	if (t < lo - HTREE_COORD_EPS || t > hi + HTREE_COORD_EPS) return;
	q.x = a.x + t * dx;
	q.y = a.y + t * dy;
	if (avoid && htree_point_inside_rect(&q, avoid)) return;
	d = (q.x - p->x) * (q.x - p->x) + (q.y - p->y) * (q.y - p->y);
	if (*best < 0.0 || d < *best) {
		*best = d;
		*result = q;
	}
}

/* the point of the path of an edge nearest to p, off the margin of the end
   segments (the arrow) and off its label rect when one is given; an end
   without a stored point is the centre of its node */
static int htree_edge_path_nearest(const HTreeEdge* e, const HTreePoint* p,
								   const HTreeRect* avoid, double margin, HTreePoint* result)
{
	std::vector<HTreePoint> path;
	HTreePoint c;
	double best = -1.0;

	if (!e->source || !e->target) return 0;
	if (e->source_point) path.push_back(*e->source_point);
	else if (htree_node_centre(e->source, &c)) path.push_back(c);
	else return 0;
	for (const HTreePolyline* pl = e->polyline; pl; pl = pl->next) path.push_back(pl->point);
	if (e->target_point) path.push_back(*e->target_point);
	else if (htree_node_centre(e->target, &c)) path.push_back(c);
	else return 0;
	for (size_t i = 0; i + 1 < path.size(); i++) {
		const HTreePoint& a = path[i];
		const HTreePoint& b = path[i + 1];
		double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy, t = 0.0;
		double lo = i == 0 ? margin : 0.0;
		double hi = i + 2 == path.size() ? 1.0 - margin : 1.0;
		if (len2 > HTREE_COORD_EPS) {
			t = ((p->x - a.x) * dx + (p->y - a.y) * dy) / len2;
		}
		t = t < lo ? lo : (t > hi ? hi : t);
		htree_foot_candidate(a, dx, dy, t, lo, hi, p, avoid, &best, result);
		if (!avoid) continue;
		/* the nearest point under the label: its border crossings and the ends */
		htree_foot_candidate(a, dx, dy, lo, lo, hi, p, avoid, &best, result);
		htree_foot_candidate(a, dx, dy, hi, lo, hi, p, avoid, &best, result);
		if (std::fabs(dx) > HTREE_COORD_EPS) {
			htree_foot_candidate(a, dx, dy, (avoid->x - a.x) / dx, lo, hi, p, avoid, &best, result);
			htree_foot_candidate(a, dx, dy, (avoid->x + avoid->width - a.x) / dx, lo, hi, p, avoid, &best, result);
		}
		if (std::fabs(dy) > HTREE_COORD_EPS) {
			htree_foot_candidate(a, dx, dy, (avoid->y - a.y) / dy, lo, hi, p, avoid, &best, result);
			htree_foot_candidate(a, dx, dy, (avoid->y + avoid->height - a.y) / dy, lo, hi, p, avoid, &best, result);
		}
	}
	if (best < 0.0 && avoid) {
		/* the label covers the free middle: beside it, else the plain nearest */
		if (margin > 0.0 && htree_edge_path_nearest(e, p, avoid, 0.0, result)) return 1;
		return htree_edge_path_nearest(e, p, NULL, margin, result);
	}
	return best >= 0.0;
}

/* The missing ends of a comment link (absolute, on the borders): the source
   on the comment border, the target on the element border, on the path of
   the commented edge, or none for a fragment (PNST 1044 9.1.1); the stored
   ends stay */
int htree_attach_link(HTreeEdge* edge)
{
	HTreePoint centre, anchor, from, p;
	const HTreePolyline* last = NULL;

	if (!edge || !edge->source || !edge->target) {
		return HTREE_BAD_PARAMETER;
	}
	if (!htree_node_centre(edge->source, &centre) || !htree_node_centre(edge->target, &anchor)) {
		return HTREE_OK;
	}
	for (const HTreePolyline* pl = edge->polyline; pl; pl = pl->next) last = pl;
	if (edge->type == htEdgeChunkLink) {
		if (edge->target_point) {
			htree_destroy_point(edge->target_point);
			edge->target_point = NULL;
		}
	} else if (edge->target_point) {
		anchor = *edge->target_point;
	} else if (edge->target_edge) {
		const HTreeRect* label = edge->target_edge->label_rect;
		if (label && (label->width <= 0.0 || label->height <= 0.0)) label = NULL;
		if (!htree_edge_path_nearest(edge->target_edge, last ? &(last->point) : &centre, label,
									 HTREE_LINK_END_MARGIN, &anchor)) {
			return HTREE_OK;
		}
		edge->target_point = htree_new_point();
		*edge->target_point = anchor;
	} else {
		from = last ? last->point : (edge->source_point ? *edge->source_point : centre);
		htree_border_toward(edge->target, &from, &anchor);
		edge->target_point = htree_new_point();
		*edge->target_point = anchor;
	}
	if (!edge->source_point) {
		htree_border_toward(edge->source, edge->polyline ? &(edge->polyline->point) : &anchor, &p);
		edge->source_point = htree_new_point();
		*edge->source_point = p;
	}
	return HTREE_OK;
}

static int htree_convert_edges_geometry_to_absolute_borders(HTDocument* doc)
{
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}

	// now we'll find the border crossing points

	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* edge = tree->edges; edge; edge = edge->next) {
			if (edge->source && (edge->source->rect || edge->source->point) &&
				edge->target && (edge->target->rect || edge->target->point)) {
				int res = htree_project_edge_to_borders(edge, 0);
				if (res != HTREE_OK) {
					return res;
				}
			}
		}
	}

	return HTREE_OK;
}

static int htree_convert_edges_geometry_to_absolute_labels(HTDocument* doc)
{
	int res;

	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}
	
	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* edge = tree->edges; edge; edge = edge->next) {
			if (edge->source && (edge->source->rect || edge->source->point) &&
				edge->target && (edge->target->rect || edge->target->point)) {
				
				if (edge->label_point) {
					// evil hack for yEd format
					if (doc->node_coord_format == coordAbsolute &&
						doc->edge_coord_format == coordLocalCenter &&
						doc->edge_pl_coord_format == coordAbsolute &&
						doc->edge_format == edgeCenter) {

						res = htree_convert_point_geometry_to_absolute(edge->label_point,
																	   edge->source_point,
																	   doc->edge_coord_format);
					} else if (edge->source->rect) {
						res = htree_convert_point_geometry_to_absolute(edge->label_point,
																	   edge->source->rect,
																	   doc->edge_coord_format);
					} else {
						res = htree_convert_point_geometry_to_absolute(edge->label_point,
																	   edge->source->point,
																	   doc->edge_coord_format);
					}
					if (res != HTREE_OK) {
						return res;
					}
				}
				if (edge->label_rect) {
					if (edge->source->rect) {
						res = htree_convert_rect_geometry_to_absolute(edge->label_rect,
																	  edge->source->rect,
																	  doc->edge_coord_format);
					} else {
						res = htree_convert_rect_geometry_to_absolute(edge->label_rect,
																	  edge->source->point,
																	  doc->edge_coord_format);
					}
					if (res != HTREE_OK) {
						return res;
					}
				}
			}
		}
	}

	return HTREE_OK;
}

static int htree_convert_edges_geometry_to_absolute(HTDocument* doc)
{
	int res;
	
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}

	if (doc->edge_coord_format != coordAbsolute || doc->edge_pl_coord_format != coordAbsolute) {
		res = htree_convert_edges_geometry_to_absolute_points(doc);
		if (res != HTREE_OK) {
			return res;
		}
	}

	/* the labels are bound to the stored source points,
	   so they convert before the border projection */
	res = htree_convert_edges_geometry_to_absolute_labels(doc);
	if (res != HTREE_OK) {
		return res;
	}

	if (doc->edge_format != edgeBorder) {
		res = htree_convert_edges_geometry_to_absolute_borders(doc);
		if (res != HTREE_OK) {
			return res;
		}
	}

	return HTREE_OK;
}

int htree_convert_document_geometry_to_absolute(HTDocument* doc)
{
	int res;
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}
	res = htree_convert_nodes_geometry_to_absolute(doc);
	if (res != HTREE_OK) {
		return res;
	}
	
/*	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* edge = tree->edges; edge; edge = edge->next) {
			if (edge->source && edge->source->rect) {
				if (edge->abs_source_rect) {
					free(edge->abs_source_rect);
				}
				edge->abs_source_rect = htree_copy_rect(edge->source->rect);
			}
			if (edge->target && edge->target->rect) {
				if (edge->abs_target_rect) {
					free(edge->abs_target_rect);
				}
				edge->abs_target_rect = htree_copy_rect(edge->target->rect);
			}
		}
		}*/
	
	res = htree_convert_edges_geometry_to_absolute(doc);
	if (res != HTREE_OK) {
		return res;
	}
	doc->node_coord_format = coordAbsolute;	
	doc->edge_coord_format = coordAbsolute;	
	doc->edge_pl_coord_format = coordAbsolute;	
	doc->edge_format = edgeBorder;
	return HTREE_OK;
}

/* -----------------------------------------------------------------------------
 * Geometry transformations implementation: absolute to format
 * ----------------------------------------------------------------------------- */

static int htree_convert_point_geometry_to_format(HTreePoint* point,
												  HTreePoint* parent,
												  HTCoordFormat format)
{
	if (!point) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}

	point->x -= parent->x;
	point->y -= parent->y;

	if (point->x != 0.0 && std::fabs(point->x) < HTREE_COORD_EPS) point->x = 0.0;
	if (point->y != 0.0 && std::fabs(point->y) < HTREE_COORD_EPS) point->y = 0.0;
	
	return HTREE_OK;
}

static int htree_convert_point_geometry_to_format(HTreePoint* point,
												  HTreeRect* parent,
												  HTCoordFormat format)
{
	if (!point) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}
	if (format == coordLeftTop) {
		point->x -= parent->x;
		point->y -= parent->y;
	} else {
		// format == coordLocalCenter
		point->x -= parent->x + parent->width / 2.0;
		point->y -= parent->y + parent->height / 2.0;
	}

	if (point->x != 0.0 && std::fabs(point->x) < HTREE_COORD_EPS) point->x = 0.0;
	if (point->y != 0.0 && std::fabs(point->y) < HTREE_COORD_EPS) point->y = 0.0;
	
	return HTREE_OK;
}

static int htree_convert_rect_geometry_to_format(HTreeRect* rect,
												 HTreePoint* parent,
												 HTCoordFormat new_format)
{
	if (!rect) {
		return HTREE_BAD_PARAMETER;
	}
	if (new_format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (new_format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}
	if (new_format == coordLeftTop) {
		rect->x -= parent->x;
		rect->y -= parent->y;
	} else {
		/* coordLocalCenter: the rect centre relative to the point */
		rect->x -= parent->x - rect->width / 2.0;
		rect->y -= parent->y - rect->height / 2.0;
	}
	return HTREE_OK;
}

static int htree_convert_rect_geometry_to_format(HTreeRect* rect,
												 HTreeRect* parent,
												 HTCoordFormat new_format)
{
	if (!rect) {
		return HTREE_BAD_PARAMETER;
	}
	if (new_format == coordNone) {
		return HTREE_BAD_PARAMETER;
	}
	if (new_format == coordAbsolute) {
		/* already in the target format */
		return HTREE_OK;
	}
	if (parent == NULL) { // no parent
		return HTREE_OK;
	}
	if (new_format == coordLeftTop) {
		rect->x -= parent->x;
		rect->y -= parent->y;		
	} else {
		// new_format == coordLocalCenter
		rect->x -= parent->x + parent->width / 2.0 - rect->width / 2.0;
		rect->y -= parent->y + parent->height / 2.0 - rect->height / 2.0;
	}
	return HTREE_OK;
}

static int htree_convert_node_tree_geometry_to_format(HTreeNode* nodes,
													  HTreeRect* parent,
													  HTCoordFormat format)
{
	if (!nodes || !parent) {
		return HTREE_BAD_PARAMETER;
	}

	for (HTreeNode* node = nodes; node; node = node->next) {
		if (node->children) {
			HTreeRect* next_parent;
			if (node->rect) {
				next_parent = node->rect;
			} else {
				next_parent = parent;
			}
			int res = htree_convert_node_tree_geometry_to_format(node->children, next_parent, format);
			if (res != HTREE_OK) {
				return res;
			}
		}
		if (node->point) {
			int res = htree_convert_point_geometry_to_format(node->point, parent, format);
			if (res != HTREE_OK) {
				return res;
			}
		}
		if (node->rect) {
			int res = htree_convert_rect_geometry_to_format(node->rect, parent, format);
			if (res != HTREE_OK) {
				return res;
			}
		}
	}
	
	return HTREE_OK;
}

static int htree_convert_nodes_geometry_to_format(HTDocument* doc,
												  HTCoordFormat new_format)
{
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}	
	if (doc->node_coord_format == new_format) {
		return HTREE_OK;
	}

	HTreeRect parent_rect;
	htree_init_rect(&parent_rect);
	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		if (!tree->nodes) {
			continue;
		}
		int res = htree_convert_node_tree_geometry_to_format(tree->nodes,
															 &parent_rect,
															 new_format);
		if (res != HTREE_OK) {
			return res;
		}
	}
	return HTREE_OK;
}

static int htree_convert_edges_geometry_to_format_points(HTDocument* doc,
														 HTCoordFormat edge_format,
														 HTCoordFormat edge_pl_format)
{
	int res;

	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}

	//DEBUG << "convert edge point from format " << doc->edge_coord_format << " to format " << edge_format << std::endl;
	
	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* edge = tree->edges; edge; edge = edge->next) {
			int both_ends = edge->source && (edge->source->rect || edge->source->point) &&
							edge->target && (edge->target->rect || edge->target->point);
			/* The per-endpoint inverse of the to-absolute pass. A transition
			   whose endpoint frame has no geometry keeps its points untouched
			   (the reconstruct owns its routing); every other edge - and any
			   edge with both frames placed - converts each end against its own
			   frame and keeps an end whose frame has none, so a comment link's
			   endpoints are never converted in one direction only (which would
			   corrupt them) and survive the round trip (polygon P-11/P-12). */
			if (edge->type == htEdgeTransition && !both_ends) {
				continue;
			}
			if (edge->source_point && edge->source &&
				(edge->source->rect || edge->source->point)) {
				if (edge->source->rect) {
					res = htree_convert_point_geometry_to_format(edge->source_point,
																 edge->source->rect,
																 edge_format);
				} else {
					res = htree_convert_point_geometry_to_format(edge->source_point,
																 edge->source->point,
																 edge_format);
				}
				if (res != HTREE_OK) {
					return res;
				}
			}
			if (edge->target_point && edge->target &&
				(edge->target->rect || edge->target->point)) {
				if (edge->target->rect) {
					res = htree_convert_point_geometry_to_format(edge->target_point,
																 edge->target->rect,
																 edge_format);
				} else {
					res = htree_convert_point_geometry_to_format(edge->target_point,
																 edge->target->point,
																 edge_format);
				}
				if (res != HTREE_OK) {
					return res;
				}
			}
			if (edge->polyline && edge->source &&
				(edge->source->rect || edge->source->point)) {
				for (HTreePolyline* pl = edge->polyline; pl; pl = pl->next) {
					if (edge->source->rect) {
						res = htree_convert_point_geometry_to_format(&(pl->point),
																	 edge->source->rect,
																	 edge_pl_format);
					} else {
						res = htree_convert_point_geometry_to_format(&(pl->point),
																	 edge->source->point,
																	 edge_pl_format);
					}
					if (res != HTREE_OK) {
						return res;
					}
				}
			}
		}
	}

	return HTREE_OK;
}

/* The center attachment of an edge end: the perpendicular foot of the
   state center on the edge's outgoing line; the foot equals the center
   (and later reframes to (0,0)) when the edge aims at the center */
static void htree_project_center_point(HTreePoint* point, const HTreePoint* toward,
									   double center_x, double center_y)
{
	double dx = toward->x - point->x;
	double dy = toward->y - point->y;
	double len2 = dx * dx + dy * dy;
	if (len2 < HTREE_LENGTH_EPS) {
		/* coinciding ends: keep the border point */
		return;
	}
	double t = ((center_x - point->x) * dx + (center_y - point->y) * dy) / len2;
	point->x += t * dx;
	point->y += t * dy;
}

static int htree_convert_edges_geometry_to_center(HTDocument* doc)
{
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}

	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* edge = tree->edges; edge; edge = edge->next) {
			if (!(edge->source && (edge->source->rect || edge->source->point) &&
				  edge->target && (edge->target->rect || edge->target->point))) {
				continue;
			}
			double scx, scy, tcx, tcy;
			if (edge->source->rect) {
				scx = edge->source->rect->x + edge->source->rect->width / 2.0;
				scy = edge->source->rect->y + edge->source->rect->height / 2.0;
			} else {
				scx = edge->source->point->x;
				scy = edge->source->point->y;
			}
			if (edge->target->rect) {
				tcx = edge->target->rect->x + edge->target->rect->width / 2.0;
				tcy = edge->target->rect->y + edge->target->rect->height / 2.0;
			} else {
				tcx = edge->target->point->x;
				tcy = edge->target->point->y;
			}
			if (edge->source_point && edge->target_point) {
				HTreePoint* toward_source;
				HTreePoint* toward_target;
				if (edge->polyline) {
					HTreePolyline* pl = edge->polyline;
					while (pl->next) pl = pl->next;
					toward_source = &(edge->polyline->point);
					toward_target = &(pl->point);
				} else {
					toward_source = edge->target_point;
					toward_target = edge->source_point;
				}
				HTreePoint old_source = *(edge->source_point);
				htree_project_center_point(edge->source_point, toward_source, scx, scy);
				htree_project_center_point(edge->target_point,
										   edge->polyline ? toward_target : &old_source,
										   tcx, tcy);
			}
		}
	}

	return HTREE_OK;
}

static int htree_convert_edges_geometry_to_format_labels(HTDocument* doc,
														 HTCoordFormat new_format,
														 HTCoordFormat new_pl_format,
														 HTEdgeFormat new_edge_format)
{
	int res;

	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}
	
	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* edge = tree->edges; edge; edge = edge->next) {
			if (edge->source && (edge->source->rect || edge->source->point) &&
				edge->target && (edge->target->rect || edge->target->point)) {
				
				if (edge->label_point) {
					// evil hack for yEd format
					if (new_format == coordLocalCenter &&
						new_pl_format == coordAbsolute &&
						new_edge_format == edgeCenter) {

						res = htree_convert_point_geometry_to_format(edge->label_point,
																	 edge->source_point,
																	 new_format);
					} else if (edge->source->rect) {
						res = htree_convert_point_geometry_to_format(edge->label_point,
																	 edge->source->rect,
																	 new_format);
					} else {
						res = htree_convert_point_geometry_to_format(edge->label_point,
																	 edge->source->point,
																	 new_format);
					}
					if (res != HTREE_OK) {
						return res;
					}
				}
				if (edge->label_rect) {
					if (edge->source->rect) {
						res = htree_convert_rect_geometry_to_format(edge->label_rect,
																	edge->source->rect,
																	new_format);
					} else {
						res = htree_convert_rect_geometry_to_format(edge->label_rect,
																	edge->source->point,
																	new_format);
					}
					if (res != HTREE_OK) {
						return res;
					}
				}
			}
		}
	}

	return HTREE_OK;
}

static int htree_convert_edges_geometry_to_format(HTDocument* doc,
												  HTCoordFormat new_format,
												  HTCoordFormat new_pl_format,
												  HTEdgeFormat new_edge_format)
{
	int res;
	
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}
	if (doc->edge_coord_format == new_format &&
		doc->edge_pl_coord_format == new_pl_format &&
		doc->edge_format == new_edge_format) {
		return HTREE_OK;
	}

	if (new_edge_format == edgeCenter) {
		res = htree_convert_edges_geometry_to_center(doc);
		if (res != HTREE_OK) {
			return res;
		}
	}

	/* the labels are bound to the projected source points */
	res = htree_convert_edges_geometry_to_format_labels(doc,
														new_format,
														new_pl_format,
														new_edge_format);
	if (res != HTREE_OK) {
		return res;
	}

	return htree_convert_edges_geometry_to_format_points(doc, new_format, new_pl_format);
}

static int htree_convert_document_geometry_to_format(HTDocument* doc,
													 HTCoordFormat new_node_coord_format,
													 HTCoordFormat new_edge_coord_format,
													 HTCoordFormat new_edge_pl_coord_format,
													 HTEdgeFormat new_edge_format)
{
	int res;
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}
	if (!doc->bounding_rect) {
		return HTREE_BAD_PARAMETER;
	}
	res = htree_convert_edges_geometry_to_format(doc, new_edge_coord_format,
												 new_edge_pl_coord_format, new_edge_format);
	if (res != HTREE_OK) {
		return res;
	}
	res = htree_convert_nodes_geometry_to_format(doc, new_node_coord_format);
	if (res != HTREE_OK) {
		return res;
	}
	HTreeRect parent;
	htree_init_rect(&parent);
	res = htree_convert_rect_geometry_to_format(doc->bounding_rect, &parent, new_node_coord_format);
	if (res != HTREE_OK) {
		return res;
	}
	doc->node_coord_format = new_node_coord_format;	
	doc->edge_coord_format = new_edge_coord_format;	
	doc->edge_pl_coord_format = new_edge_pl_coord_format;	
	doc->edge_format = new_edge_format;
	return HTREE_OK;
}

/* -----------------------------------------------------------------------------
 * Geometry transformations interface
 * ----------------------------------------------------------------------------- */

int htree_node_is_descendant(const HTreeNode* parent, const HTreeNode* node)
{
	for (const HTreeNode* c = parent->children; c; c = c->next) {
		if (c == node || htree_node_is_descendant(c, node)) {
			return 1;
		}
	}
	return 0;
}

/* The bounding rect of the children of a parent together with the labels of
   the transitions the parent encloses: a label belongs to the area of the
   node that owns both of its ends */
int htree_children_bounding_rect(HTreeNode* parent, const HTreeEdge* edges,
										HTreeRect** result)
{
	std::vector<h2d::Point2dD> points;
	std::vector<h2d::FRectD> rects;

	/* comments do not enlarge the parent border (SM, composite or region), so a
	   comment may lie outside its parent, consistent with the model-side extent */
	int res = htree_get_nodes_collections(parent->children, points, rects, 1);
	if (res != HTREE_OK) {
		return res;
	}
	for (const HTreeEdge* e = edges; e; e = e->next) {
		if (!e->source || !e->target ||
			htree_node_is_comment(e->source) || htree_node_is_comment(e->target) ||
			!htree_node_is_descendant(parent, e->source) ||
			!htree_node_is_descendant(parent, e->target)) {
			continue;
		}
		if (e->label_point) {
			points.push_back(htree_point_to_homog(e->label_point));
		}
		if (e->label_rect) {
			rects.push_back(htree_rect_to_homog(e->label_rect));
		}
	}
	return htree_construct_bounding_rect(points, rects, result);
}

/* The preserving reconstruction: the existing geometry is never modified,
   the missing children are shelf-placed inside the parent, the parent rect
   is created when missing or grown (grow-only) when the content overflows */
/* clear the geometry of a node subtree, so the reconstruction rebuilds it all */
void htree_clean_tree_geometry(HTreeNode* node)
{
	for (; node; node = node->next) {
		if (node->rect) { htree_destroy_rect(node->rect); node->rect = NULL; }
		if (node->point) { htree_destroy_point(node->point); node->point = NULL; }
		if (node->children) htree_clean_tree_geometry(node->children);
	}
}

/* shift one node and its whole subtree (not its siblings) by (dx, dy) */
void htree_shift_subtree(HTreeNode* node, double dx, double dy)
{
	HTreeNode* c;
	if (!node) return;
	if (node->rect) { node->rect->x += dx; node->rect->y += dy; }
	if (node->point) { node->point->x += dx; node->point->y += dy; }
	for (c = node->children; c; c = c->next)
		htree_shift_subtree(c, dx, dy);
}

static int htree_reconstruct_nodes_geometry(HTreeNode* parent, const HTreeEdge* edges,
											int reconstruct_parent)
{
	double origin_x, origin_y, shelf_limit;
	double shelf_x, shelf_y, row_h;
	HTreeNode* node;

	if (!parent) {
		return HTREE_BAD_PARAMETER;
	}

	if (parent->rect) {
		origin_x = parent->rect->x;
		origin_y = parent->rect->y;
		shelf_limit = parent->rect->width;
	} else {
		origin_x = origin_y = 0.0;
		shelf_limit = HTREE_SHELF_COLUMNS * (NODE_WIDTH + PADDING) + PADDING;
	}
	shelf_x = origin_x + PADDING;
	shelf_y = origin_y + PADDING;
	row_h = 0.0;

	/* the preserving fill: place only the nodes with no geometry, in the child order */
	for (node = parent->children; node; node = node->next) {
		double w = 0.0, h = 0.0;
		int place = 0;
		if (node->type == htPoint) {
			if (!node->point) {
				w = h = PADDING;
				place = 1;
			}
		} else if (!node->rect) {
			w = node->role == htRoleChoice ? CHOICE_SIZE : NODE_WIDTH;
			h = node->role == htRoleChoice ? CHOICE_SIZE : NODE_HEIGHT;
			place = 1;
		}
		if (place) {
			if (shelf_x > origin_x + PADDING &&
				shelf_x + w + PADDING > origin_x + shelf_limit) {
				/* wrap the shelf row */
				shelf_x = origin_x + PADDING;
				shelf_y += row_h + PADDING;
				row_h = 0.0;
			}
			if (node->type == htPoint) {
				node->point = htree_new_point_coord(shelf_x, shelf_y);
			} else {
				node->rect = htree_new_rect_coord(shelf_x, shelf_y, w, h);
			}
		}
		if (node->children) {
			int res = htree_reconstruct_nodes_geometry(node, edges, 1);
			if (res != HTREE_OK) {
				return res;
			}
		}
		if (place) {
			/* advance the shelf by the node's final size: the recursion above
			   may have grown a composite past its default width, and advancing
			   by the initial w would overlap the next sibling */
			double adv_w = w, adv_h = h;
			if (node->rect) {
				adv_w = node->rect->width;
				adv_h = node->rect->height;
			}
			shelf_x += adv_w + PADDING;
			if (adv_h > row_h) {
				row_h = adv_h;
			}
		}
	}

	if (parent->children) {
		HTreeRect* bbox = NULL;
		int res = htree_children_bounding_rect(parent, edges, &bbox);
		if (res != HTREE_OK) {
			return res;
		}
		if (bbox && !htree_empty_rect(bbox)) {
			if (parent->rect) {
				/* grow-only: never shrink or move the authored rect */
				double x2 = parent->rect->x + parent->rect->width;
				double y2 = parent->rect->y + parent->rect->height;
				double bx2 = bbox->x + bbox->width + PADDING;
				double by2 = bbox->y + bbox->height + PADDING;
				if (bbox->x - PADDING < parent->rect->x) {
					parent->rect->x = bbox->x - PADDING;
				}
				if (bbox->y - PADDING < parent->rect->y) {
					parent->rect->y = bbox->y - PADDING;
				}
				parent->rect->width = (bx2 > x2 ? bx2 : x2) - parent->rect->x;
				parent->rect->height = (by2 > y2 ? by2 : y2) - parent->rect->y;
			} else if (reconstruct_parent) {
				parent->rect = htree_new_rect_coord(bbox->x - PADDING, bbox->y - PADDING,
													bbox->width + 2 * PADDING,
													bbox->height + 2 * PADDING);
			}
		}
		if (bbox) {
			htree_destroy_rect(bbox);
		}
	}

	return HTREE_OK;
}

/* The box of the node: a point node is a degenerate rect, so the attachment
   of an edge end lands on the point itself */
int htree_node_box(const HTreeNode* node, double* x, double* y, double* w, double* h)
{
	if (node->rect) {
		*x = node->rect->x; *y = node->rect->y;
		*w = node->rect->width; *h = node->rect->height;
		return 1;
	}
	if (node->point) {
		*x = node->point->x; *y = node->point->y;
		*w = *h = 0.0;
		return 1;
	}
	return 0;
}

static double htree_inset(double margin, double side)
{
	double limit = side / 4.0;
	if (margin > PADDING) margin = PADDING;
	return margin < limit ? margin : limit;
}

/* The shortest attachment that does not run into a border parallel to it:
   perpendicular through the overlap when the nodes share a band, otherwise
   the closest ends of the borders facing along the wider gap. Returns 0 for
   the overlapping and nested nodes, which keep the center projection. */
int htree_attach_edge_minimal(HTreeEdge* edge)
{
	double ax, ay, aw, ah, bx, by, bw, bh;
	double ax2, ay2, bx2, by2, sepx, sepy, m;
	double px, py, qx, qy;

	if (!htree_node_box(edge->source, &ax, &ay, &aw, &ah) ||
		!htree_node_box(edge->target, &bx, &by, &bw, &bh)) {
		return 0;
	}
	ax2 = ax + aw; ay2 = ay + ah;
	bx2 = bx + bw; by2 = by + bh;
	sepx = (bx - ax2 > ax - bx2) ? bx - ax2 : ax - bx2;
	sepy = (by - ay2 > ay - by2) ? by - ay2 : ay - by2;

	if (sepx <= 0.0 && sepy <= 0.0) {
		/* one node encloses the other: cross to the nearest of its borders,
		   the partly overlapping nodes keep the center projection */
		int a_out = (ax <= bx && ay <= by && ax2 >= bx2 && ay2 >= by2);
		int b_out = (bx <= ax && by <= ay && bx2 >= ax2 && by2 >= ay2);
		double ox, oy, ox2, oy2, ix, iy, ix2, iy2, l, r, t, d, c;

		if (!a_out && !b_out) {
			return 0;
		}
		if (a_out) {
			ox = ax; oy = ay; ox2 = ax2; oy2 = ay2;
			ix = bx; iy = by; ix2 = bx2; iy2 = by2;
		} else {
			ox = bx; oy = by; ox2 = bx2; oy2 = by2;
			ix = ax; iy = ay; ix2 = ax2; iy2 = ay2;
		}
		l = ix - ox; r = ox2 - ix2; t = iy - oy; d = oy2 - iy2;
		if (l <= r && l <= t && l <= d) {
			c = (iy + iy2) / 2.0;
			px = ox; py = c; qx = ix; qy = c;
		} else if (r <= t && r <= d) {
			c = (iy + iy2) / 2.0;
			px = ox2; py = c; qx = ix2; qy = c;
		} else if (t <= d) {
			c = (ix + ix2) / 2.0;
			px = c; py = oy; qx = c; qy = iy;
		} else {
			c = (ix + ix2) / 2.0;
			px = c; py = oy2; qx = c; qy = iy2;
		}
		if (!a_out) {
			/* the enclosed node is the source */
			c = px; px = qx; qx = c;
			c = py; py = qy; qy = c;
		}
		edge->source_point = htree_new_point_coord(px, py);
		edge->target_point = htree_new_point_coord(qx, qy);
		{
			HTreePoint p = {px, py}, q = {qx, qy};
			htree_snap_choice_ends(edge, &q, &p);
		}
		return 1;
	}

	if (sepy <= 0.0) {
		/* the horizontal band: perpendicular through the middle of the overlap */
		double top = ay > by ? ay : by;
		double bottom = ay2 < by2 ? ay2 : by2;
		py = qy = (top + bottom) / 2.0;
		if (bx >= ax2) { px = ax2; qx = bx; } else { px = ax; qx = bx2; }
	} else if (sepx <= 0.0) {
		double left = ax > bx ? ax : bx;
		double right = ax2 < bx2 ? ax2 : bx2;
		px = qx = (left + right) / 2.0;
		if (by >= ay2) { py = ay2; qy = by; } else { py = ay; qy = by2; }
	} else if (sepx >= sepy) {
		/* the diagonal placement: step off the corner only as far as the
		   45 degree incidence bound allows */
		m = (sepx - sepy) / 2.0;
		if (bx >= ax2) { px = ax2; qx = bx; } else { px = ax; qx = bx2; }
		if (by >= ay2) {
			py = ay2 - htree_inset(m, ah); qy = by + htree_inset(m, bh);
		} else {
			py = ay + htree_inset(m, ah); qy = by2 - htree_inset(m, bh);
		}
	} else {
		m = (sepy - sepx) / 2.0;
		if (by >= ay2) { py = ay2; qy = by; } else { py = ay; qy = by2; }
		if (bx >= ax2) {
			px = ax2 - htree_inset(m, aw); qx = bx + htree_inset(m, bw);
		} else {
			px = ax + htree_inset(m, aw); qx = bx2 - htree_inset(m, bw);
		}
	}

	edge->source_point = htree_new_point_coord(px, py);
	edge->target_point = htree_new_point_coord(qx, qy);
	{
		HTreePoint p = {px, py}, q = {qx, qy};
		htree_snap_choice_ends(edge, &q, &p);
	}
	return 1;
}

/* The side loop of a self-transition: a small loop outside the right
   border (or the bottom one), the ends PADDING apart around the middle */
int htree_reconstruct_edge_loop(HTreeEdge* edge, int bottom_side)
{
	const HTreeRect* r;
	double right, bottom, cx, cy;

	if (!edge || !edge->source || !edge->source->rect) {
		return HTREE_BAD_PARAMETER;
	}
	r = edge->source->rect;
	right = r->x + r->width;
	bottom = r->y + r->height;
	cx = r->x + r->width / 2.0;
	cy = r->y + r->height / 2.0;
	edge->source_point = htree_new_point();
	edge->target_point = htree_new_point();
	edge->polyline = htree_new_polyline();
	edge->polyline->next = htree_new_polyline();
	if (bottom_side) {
		edge->source_point->x = cx - PADDING; edge->source_point->y = bottom;
		edge->target_point->x = cx + PADDING; edge->target_point->y = bottom;
		edge->polyline->point.x = cx - PADDING; edge->polyline->point.y = bottom + PADDING;
		edge->polyline->next->point.x = cx + PADDING; edge->polyline->next->point.y = bottom + PADDING;
	} else {
		edge->source_point->x = right; edge->source_point->y = cy - PADDING;
		edge->target_point->x = right; edge->target_point->y = cy + PADDING;
		edge->polyline->point.x = right + PADDING; edge->polyline->point.y = cy - PADDING;
		edge->polyline->next->point.x = right + PADDING; edge->polyline->next->point.y = cy + PADDING;
	}
	return HTREE_OK;
}

/* The preserving edge reconstruction: only the edges with no geometry
   of their own get the straight center-to-center attachment (projected
   onto the borders) or, for the loops, a small side loop */
static int htree_reconstruct_edges_geometry(HTreeEdge* edges)
{
	for (HTreeEdge* edge = edges; edge; edge = edge->next) {
		/* the comment links follow, on the attached transitions */
		if (edge->source && edge->source->type == htComment) {
			continue;
		}
		if (!(edge->source && (edge->source->rect || edge->source->point) &&
			  edge->target && (edge->target->rect || edge->target->point))) {
			continue;
		}
		if (edge->source_point || edge->target_point || edge->polyline) {
			/* partially specified edges are preserved */
			continue;
		}
		if (edge->source == edge->target) {
			htree_reconstruct_edge_loop(edge, 0);
		} else if (!htree_attach_edge_minimal(edge)) {
			int res = htree_project_edge_to_borders(edge, 1);
			if (res != HTREE_OK) {
				return res;
			}
		}
	}
	for (HTreeEdge* edge = edges; edge; edge = edge->next) {
		if (edge->source && edge->source->type == htComment && edge->target) {
			int res = htree_attach_link(edge);
			if (res != HTREE_OK) {
				return res;
			}
		}
	}
	return HTREE_OK;
}

/* Grow the explicit SM border (grow-only) to cover the tree content
   including the reconstructed edge geometry; the comments count only on
   request (the layered layout), the preserving reconstruction leaves an
   outside comment outside */
int htree_grow_sm_border(HTree* tree, int with_comments)
{
	if (!(tree->nodes && !tree->nodes->next &&
		  tree->nodes->type == htTree && tree->nodes->rect)) {
		return HTREE_OK;
	}

	std::vector<h2d::Point2dD> points;
	std::vector<h2d::FRectD> rects;
	if (tree->nodes->children) {
		int res = htree_get_nodes_collections(tree->nodes->children, points, rects, !with_comments);
		if (res != HTREE_OK) {
			return res;
		}
	}
	int res = htree_get_edges_collections(tree->edges, points, rects, !with_comments);
	if (res != HTREE_OK) {
		return res;
	}

	HTreeRect* content = NULL;
	res = htree_construct_bounding_rect(points, rects, &content);
	if (res != HTREE_OK) {
		return res;
	}
	if (content) {
		if (!htree_empty_rect(content)) {
			HTreeRect* b = tree->nodes->rect;
			double x2 = b->x + b->width;
			double y2 = b->y + b->height;
			double cx2 = content->x + content->width + PADDING;
			double cy2 = content->y + content->height + PADDING;
			if (content->x - PADDING < b->x) {
				b->x = content->x - PADDING;
			}
			if (content->y - PADDING < b->y) {
				b->y = content->y - PADDING;
			}
			b->width = (cx2 > x2 ? cx2 : x2) - b->x;
			b->height = (cy2 > y2 ? cy2 : y2) - b->y;
		}
		htree_destroy_rect(content);
	}
	return HTREE_OK;
}

/* The update keeps the preset label sizes of the edges whose ends have no
   geometry yet (the conversion drops the geometry of such edges), converts
   the drawn geometry to the canonical form and restores the presets */
static int htree_prepare_update(HTDocument* doc)
{
	std::vector<std::pair<HTreeEdge*, HTreeRect> > presets;
	int res;

	for (HTree* tree = doc->trees; tree; tree = tree->next) {
		for (HTreeEdge* e = tree->edges; e; e = e->next) {
			if (e->label_rect && e->source && e->target &&
				(!(e->source->rect || e->source->point) || !(e->target->rect || e->target->point))) {
				presets.push_back(std::make_pair(e, *e->label_rect));
			}
		}
	}
	res = htree_convert_document_geometry_to_absolute(doc);
	if (res != HTREE_OK) {
		return res;
	}
	for (size_t k = 0; k < presets.size(); k++) {
		HTreeEdge* e = presets[k].first;
		if (!e->label_rect) e->label_rect = htree_new_rect();
		e->label_rect->x = e->label_rect->y = 0.0;
		e->label_rect->width = presets[k].second.width;
		e->label_rect->height = presets[k].second.height;
	}
	return HTREE_OK;
}

static int htree_rebuild_document_geometry(HTDocument* doc, int reconstruct_sm,
										   const HTLayoutOptions* layout, HTRebuildMode mode)
{
	int res;
	HTCoordFormat node_coord_format, edge_coord_format, edge_pl_coord_format;
	HTEdgeFormat edge_format;
	HTLayoutOptions opts;

	if (!doc || !doc->trees) {
		return HTREE_BAD_PARAMETER;
	}
	if (mode != htRebuildFull && !layout) {
		htree_default_layout_options(&opts);
		layout = &opts;
	}
	if (layout) {
		res = htree_layout_check_options(layout, &opts);
		if (res != HTREE_OK) {
			return res;
		}
	}

	node_coord_format = doc->node_coord_format;
	edge_coord_format = doc->edge_coord_format;
	edge_pl_coord_format = doc->edge_pl_coord_format;
	edge_format = doc->edge_format;

	if (layout) {
		/* the full layout rebuilds the geometry from the structure in the
		   canonical form; the incoming geometry is not converted (the
		   conversion drops the preset label sizes of the unplaced edges) */
		int many = doc->trees->next != NULL, k = 0;
		std::vector<int> drawn;
		if (mode != htRebuildFull) {
			res = htree_prepare_update(doc);
			if (res != HTREE_OK) {
				return res;
			}
			for (HTree* tree = doc->trees; tree; tree = tree->next) {
				drawn.push_back(htree_tree_has_geometry(tree));
			}
		}
		for (HTree* tree = doc->trees; tree; tree = tree->next, k++) {
			/* a document with several machines draws every border */
			res = htree_layout_tree(tree, reconstruct_sm || many, &opts, mode);
			if (res != HTREE_OK) {
				return res;
			}
		}
		if (many) {
			/* the arrange places the machines anew, in a row */
			res = htree_layout_place_trees(doc, &opts, mode == htRebuildUpdate ? &drawn[0] : NULL);
			if (res != HTREE_OK) {
				return res;
			}
		}
		doc->node_coord_format = coordAbsolute;
		doc->edge_coord_format = coordAbsolute;
		doc->edge_pl_coord_format = coordAbsolute;
		doc->edge_format = edgeBorder;
	} else {
		res = htree_convert_document_geometry_to_absolute(doc);
		if (res != HTREE_OK) {
			return res;
		}
	}

	for (HTree* tree = doc->trees; tree && !layout; tree = tree->next) {
		if (tree->nodes) {
			res = htree_reconstruct_nodes_geometry(tree->nodes, tree->edges, reconstruct_sm);
			if (res != HTREE_OK) {
				return res;
			}
		}
		res = htree_reconstruct_edges_geometry(tree->edges);
		if (res != HTREE_OK) {
			return res;
		}
		res = htree_grow_sm_border(tree, 0);
		if (res != HTREE_OK) {
			return res;
		}
	}

	if (doc->bounding_rect) {
		htree_destroy_rect(doc->bounding_rect);
		doc->bounding_rect = NULL;
	}

	res = htree_build_bounding_rect(doc, &(doc->bounding_rect));
	if (res != HTREE_OK) {
		return res;
	}

	if (node_coord_format == coordNone) {
		/* a geometry-less document reconstructs into the canonical form */
		return HTREE_OK;
	}

	return htree_convert_document_geometry_to_format(doc, node_coord_format,
													 edge_coord_format,
													 edge_pl_coord_format,
													 edge_format);
}

int htree_reconstruct_document_geometry(HTDocument* doc, int reconstruct_sm,
										const HTLayoutOptions* layout)
{
	return htree_rebuild_document_geometry(doc, reconstruct_sm, layout, htRebuildFull);
}

int htree_update_document_geometry(HTDocument* doc, int reconstruct_sm,
								   const HTLayoutOptions* layout)
{
	return htree_rebuild_document_geometry(doc, reconstruct_sm, layout, htRebuildUpdate);
}

int htree_arrange_document_geometry(HTDocument* doc, int reconstruct_sm,
									const HTLayoutOptions* layout)
{
	return htree_rebuild_document_geometry(doc, reconstruct_sm, layout, htRebuildArrange);
}

int htree_convert_document_geometry(HTDocument* doc,
									HTCoordFormat new_node_coord_format,
									HTCoordFormat new_edge_coord_format,
									HTCoordFormat new_edge_pl_coord_format,
									HTEdgeFormat new_edge_format)
{
	int res;
	if (!doc) {
		return HTREE_BAD_PARAMETER;
	}
	if (!doc->trees) {
		/* an empty document: just switch the format fields */
		doc->node_coord_format = new_node_coord_format;
		doc->edge_coord_format = new_edge_coord_format;
		doc->edge_pl_coord_format = new_edge_pl_coord_format;
		doc->edge_format = new_edge_format;
		return HTREE_OK;
	}

/*	DEBUG << "Start format: node coord " << doc->node_coord_format <<
		" edge coord " << doc->edge_coord_format <<
		" edge coord " << doc->edge_pl_coord_format <<
		" edge " << doc->edge_format << std::endl;

		htree_print_document(doc);*/
	
	res = htree_convert_document_geometry_to_absolute(doc);
	if (res != HTREE_OK) {
		return res;
	}

	if (doc->bounding_rect) {
		htree_destroy_rect(doc->bounding_rect);
		doc->bounding_rect = NULL;
	}
	res = htree_build_bounding_rect(doc, &(doc->bounding_rect));
	if (res != HTREE_OK) {
		return res;
	}
	
/*	DEBUG << "Absolute format: node coord " << doc->node_coord_format <<
		" edge coord " << doc->edge_coord_format <<
		" edge coord " << doc->edge_pl_coord_format <<
		" edge " << doc->edge_format << std::endl;

		htree_print_document(doc);*/
	
	return htree_convert_document_geometry_to_format(doc,
													 new_node_coord_format,
													 new_edge_coord_format,
													 new_edge_pl_coord_format,
													 new_edge_format);
}
