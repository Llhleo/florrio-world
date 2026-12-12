#include "world/petal_hitboxes.hpp"

#include "world/world_catalog.hpp"
#include "world/combat_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace florr::world {
namespace {

#include "world/petal_hitbox_data.inc"

constexpr double relative_tolerance = 0.0001;
constexpr int max_subdivision_depth = 12;

double cross(core::Vec2 a, core::Vec2 b) {
  return a.x * b.y - a.y * b.x;
}

double point_segment_dist2(core::Vec2 point, core::Vec2 start, core::Vec2 end) {
  const auto nearest = start + (end - start) * segment_fraction(start, end, point);
  return (point - nearest).squared_length();
}

double segment_dist2(core::Vec2 p, core::Vec2 q, core::Vec2 a, core::Vec2 b) {
  const auto pq = q - p;
  const auto ab = b - a;
  const auto offset = a - p;
  const double divisor = cross(pq, ab);
  if (divisor != 0) {
    const double t = cross(offset, ab) / divisor;
    const double u = cross(offset, pq) / divisor;
    if (t >= 0 && t <= 1 && u >= 0 && u <= 1) return 0;
  }
  // For parallel, collinear and degenerate segments as well as noncrossing
  // segments, the minimum occurs at an endpoint of one of the segments.
  return std::min({point_segment_dist2(p, a, b), point_segment_dist2(q, a, b),
                   point_segment_dist2(a, p, q), point_segment_dist2(b, p, q)});
}

core::Vec2 rotate(core::Vec2 v, double c, double s) {
  return {c * v.x - s * v.y, s * v.x + c * v.y};
}

bool sweep_capsule(core::Vec2 from, core::Vec2 to, core::Vec2 a, core::Vec2 b,
                   double radius, double endpoint_radius, double theta_from,
                   double theta_to, double tolerance, int depth) {
  const double theta = std::midpoint(theta_from, theta_to);
  const double c = std::cos(theta);
  const double s = std::sin(theta);
  const auto box_a = rotate(a, c, s);
  const auto box_b = rotate(b, c, s);
  const double distance = segment_dist2(from, to, box_a, box_b);
  // Each rotated endpoint moves at most its distance from the origin
  // times the angle displacement. The same bound holds along the entire
  // capsule center line. Exact linear sweeps against the static midpoint
  // shape, dilated/eroded by this bound, reject/accept whole intervals.
  const double margin = endpoint_radius * std::abs(theta_to - theta_from) * 0.5;
  const double upper = radius + margin;
  if (distance >= upper * upper) return false;
  const double lower = radius - margin;
  if (lower > 0 && distance < lower * lower) return true;
  // Only a nearly grazing interval remains ambiguous. Prefer not to lose
  // a potential contact, with at most 2 * margin of geometric overreach.
  if (margin <= tolerance || depth >= max_subdivision_depth) return true;
  const core::Vec2 middle{std::midpoint(from.x, to.x), std::midpoint(from.y, to.y)};
  return sweep_capsule(from, middle, a, b, radius, endpoint_radius, theta_from, theta,
                       tolerance, depth + 1) ||
         sweep_capsule(middle, to, a, b, radius, endpoint_radius, theta, theta_to,
                       tolerance, depth + 1);
}

}  // namespace

MobHitbox experimental_mob_hitbox(Mob kind) {
  return find_hitbox(kind);
}

core::Aabb swept_disc_bounds(core::Vec2 from, core::Vec2 to, double radius) {
  return {std::min(from.x, to.x) - radius, std::min(from.y, to.y) - radius,
          std::max(from.x, to.x) + radius, std::max(from.y, to.y) + radius};
}

bool swept_mob_hitbox(core::Vec2 petal_from, core::Vec2 petal_to, double petal_radius,
                      core::Vec2 mob_from, core::Vec2 mob_to, core::Vec2 facing_from,
                      core::Vec2 facing_to, double target_radius, MobHitbox shape) {
  if (shape.parts.empty() || !facing_from.finite() || !facing_to.finite() ||
      facing_from.squared_length() == 0 || facing_to.squared_length() == 0) {
    return swept_overlap(petal_from, petal_to, mob_from, mob_to, petal_radius + target_radius);
  }
  const auto from = petal_from - mob_from;
  const auto to = petal_to - mob_to;
  const double theta_from = std::atan2(facing_from.y, facing_from.x);
  const double theta_to = theta_from + std::remainder(
      std::atan2(facing_to.y, facing_to.x) - theta_from, tau);
  for (const auto& part : shape.parts) {
    const auto a = part.a * target_radius;
    const auto b = part.b * target_radius;
    if (sweep_capsule(from, to, a, b, part.radius * target_radius + petal_radius,
                      std::max(a.length(), b.length()), theta_from, theta_to,
                      target_radius * relative_tolerance, 0)) {
      return true;
    }
  }
  return false;
}

}  // namespace florr::world
