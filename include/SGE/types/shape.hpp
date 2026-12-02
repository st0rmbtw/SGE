#pragma once

#ifndef SGE_TYPES_SHAPE_HPP_
#define SGE_TYPES_SHAPE_HPP_

#include <cstdint>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include "color.hpp"
#include "anchor.hpp"

namespace sge {

namespace Shape {
    using Type = uint8_t;

    enum : Type {
        Rect = 0,
        Circle,
        Arc
    };
}

class CornerRadius {
public:
    enum class Type : uint8_t {
        Absolute = 0,
        Relative = 1
    };

public:
    CornerRadius() = default;

    explicit CornerRadius(Type type, glm::vec4 values) : 
        m_values(values),
        m_type(type) {}

    static inline CornerRadius Relative(glm::vec4 values) {
        return CornerRadius(Type::Relative, values);
    }

    static inline CornerRadius Relative(float topLeft, float topRight, float bottomLeft, float bottomRight) {
        return CornerRadius(Type::Relative, glm::vec4(topLeft, topRight, bottomLeft, bottomRight));
    }

    static inline CornerRadius Relative(float all) {
        return CornerRadius(Type::Relative, glm::vec4(all));
    }

    static inline CornerRadius Absolute(glm::vec4 values) {
        return CornerRadius(Type::Absolute, values);
    }

    static inline CornerRadius Absolute(float topLeft, float topRight, float bottomLeft, float bottomRight) {
        return CornerRadius(Type::Absolute, glm::vec4(topLeft, topRight, bottomLeft, bottomRight));
    }

    static inline CornerRadius Absolute(float all) {
        return CornerRadius(Type::Absolute, glm::vec4(all));
    }

public:
    [[nodiscard]]
    inline glm::ivec4 values() const {
        return m_values;
    }

    [[nodiscard]]
    inline Type type() const {
        return m_type;
    }

    [[nodiscard]]
    inline bool is_absolute() const {
        return m_type == Type::Absolute;
    }

    [[nodiscard]]
    inline bool is_relative() const {
        return m_type == Type::Relative;
    }

private:
    glm::vec4 m_values{ 0 };
    Type m_type{ Type::Absolute };
};

struct ShapeCircle {
    float radius{ 0.0f };
    LinearRgba color{ sge::color::WHITE };
    float borderThickness{ 0.0f };
    LinearRgba borderColor{ sge::color::TRANSPARENT };
    Anchor anchor{ sge::Anchor::Center };
};

struct ShapeRect {
    glm::vec2 size{ 0.0f };
    LinearRgba color{ sge::color::WHITE };
    float borderThickness{ 0.0f };
    LinearRgba borderColor{ sge::color::TRANSPARENT };
    CornerRadius cornerRadius{};
    Anchor anchor{ sge::Anchor::Center };
};

struct ShapeArc {
    float outerRadius;
    float innerRadius;
    /// @note In radians
    float startAngle;
    /// @note In radians
    float endAngle;
    sge::LinearRgba color;
    Anchor anchor{ sge::Anchor::Center };
};

struct ShapeLine {

};

} // namespace sge

#endif