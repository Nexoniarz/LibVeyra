/* See include/veyra/veyra.h */
#include "../include/veyra/veyra.h"

namespace veyra {

Engine::Engine(const MatchDom &dom) : dom_(dom), engine_(std::make_unique<css::StyleEngine>(dom, config_)) {}

void Engine::add_stylesheet(std::string css)
{
    css::ParseOptions o;
    o.check = css::check_declaration;
    author_.push_back(css::parse_stylesheet(std::move(css), o));
    push();
}

void Engine::add_user_stylesheet(std::string css)
{
    css::ParseOptions o;
    o.check = css::check_declaration;
    user_.push_back(css::parse_stylesheet(std::move(css), o));
    push();
}

void Engine::clear_stylesheets()
{
    author_.clear();
    user_.clear();
    push();
}

std::vector<css::FontFaceRule> Engine::font_faces() const
{
    std::vector<css::FontFaceRule> out;
    for (const auto *list : { &user_, &author_ })
        for (const auto &s : *list)
            for (css::FontFaceRule &f : css::collect_font_faces(*s)) out.push_back(std::move(f));
    return out;
}

std::vector<css::ImportRule> Engine::imports() const
{
    std::vector<css::ImportRule> out;
    for (const auto *list : { &user_, &author_ })
        for (const auto &s : *list)
            for (css::ImportRule &f : css::collect_imports(*s)) out.push_back(std::move(f));
    return out;
}

void Engine::push()
{
    std::vector<css::SheetInput> in;
    for (auto &s : user_) in.push_back({ s.get(), css::CascadeOrigin::User });
    for (auto &s : author_) in.push_back({ s.get(), css::CascadeOrigin::Author });
    engine_->set_sheets(std::move(in));
}

void Engine::set_viewport(double width, double height)
{
    config_.media.width = config_.media.device_width = width;
    config_.media.height = config_.media.device_height = height;
    config_.compute.viewport_width = width;
    config_.compute.viewport_height = height;
    engine_->set_config(config_);
}

void Engine::set_reduced_motion(bool reduced)
{
    config_.media.reduced_motion = reduced;
    engine_->set_config(config_);
}

void Engine::set_default_font_size(double px)
{
    if (!(px > 0)) return;
    config_.compute.medium_font_px = px;
    config_.media.font_px = px;
    engine_->set_config(config_);
}

void Engine::set_user_agent_sheet(bool on)
{
    config_.use_ua_sheet = on;
    engine_->set_config(config_);
}

bool Engine::declared(ElementHandle element, std::string_view property) const
{
    css::PropertyId id = css::property_by_name(property);
    return id != css::PropertyId::Invalid && engine_->declared(element, id);
}

void Engine::set_dark_mode(bool dark)
{
    config_.media.dark = dark;
    config_.compute.dark = dark;
    engine_->set_config(config_);
}

void Engine::set_media(const css::MediaValues &media)
{
    config_.media = media;
    config_.compute.viewport_width = media.width;
    config_.compute.viewport_height = media.height;
    engine_->set_config(config_);
}

void Engine::restyle(ElementHandle root) { engine_->update(root); }
void Engine::restyle_subtree(ElementHandle element) { engine_->update_subtree(element); }

std::unique_ptr<css::LayoutBox> Engine::layout(const css::LayoutHost &host, ElementHandle root, double viewport_width,
                                               double viewport_height)
{
    std::unique_ptr<css::LayoutBox> box;
    engine_->set_container_sizes({});
    for (int pass = 0; pass < 4; pass++) {
        engine_->update(root);
        box = css::layout_document(host, *engine_, root, viewport_width, viewport_height);
        if (!box || !engine_->needs_container_sizes() || !css::collect_container_sizes(*box, *engine_))
            break;
    }
    return box;
}

css::PagedLayout Engine::layout_pages(const css::LayoutHost &host, ElementHandle root, const css::PageOptions &options)
{
    engine_->set_container_sizes({});
    engine_->update(root);
    return css::layout_pages(host, *engine_, root, options);
}

std::string Engine::computed(ElementHandle element, std::string_view property) const
{
    const ComputedStyle *s = engine_->style(element);
    if (!s)
        return {};
    if (property.size() > 2 && property[0] == '-' && property[1] == '-') { /* a custom property */
        auto it = s->custom().find(std::string(property));
        return it == s->custom().end() ? std::string() : it->second;
    }
    css::PropertyId id = css::property_by_name(property);
    if (id == css::PropertyId::Invalid)
        return {};
    return css::serialize(s->get(id));
}

const ComputedStyle *Engine::style(ElementHandle element) const { return engine_->style(element); }

const ComputedStyle *Engine::pseudo_style(ElementHandle element, css::StyledPseudo pseudo) const
{
    const css::ElementStyle *e = engine_->get(element);
    return e ? e->pseudo_style(pseudo) : nullptr;
}

} // namespace veyra
