// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <obs.hpp>
#include <graphics/vec2.h>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonDocument>
#include <callback/proc.h>
#include <QUrlQuery>
#include <memory>

namespace productor {
class NormalBus {
    static constexpr auto espejoId = "tchurch_productor_espejo_video";

    struct Capa {
        OBSSceneAutoRelease escena;
        OBSSourceAutoRelease fuente;
        obs_sceneitem_t *item = nullptr, *fondo = nullptr, *camara = nullptr;
        QString ruta;
        bool foto = false, bucle = false;
        QElapsedTimer carga;
        uint32_t ancho = 0, alto = 0, mediaW = 0, mediaH = 0;
        int canal = -1;

        explicit Capa(const char *nombre) : escena(obs_scene_create_private(nombre)) {}
        obs_source_t *salida() const {
            return escena ? obs_scene_get_source(escena) : nullptr;
        }
        bool enCanal() const {
            if (canal < 0)
                return false;
            OBSSourceAutoRelease actual = obs_get_output_source(canal);
            return actual.Get() == salida();
        }
        ~Capa() {
            if (enCanal())
                obs_set_output_source(canal, nullptr);
        }
    };
    using CapaPtr = std::unique_ptr<Capa>;
    CapaPtr video_, musica_, graficos_;
    OBSSourceAutoRelease preparado_, retenido_;
    // Keep the private decoder paused off the program bus while the host speaks.
    // A matched active ref prevents FFmpeg's deactivate/activate pair from
    // rewinding the source. There is no output slot or audio monitor while held.
    void liberarPausa() {
        if (retenido_) {
            obs_source_dec_active(retenido_);
            retenido_ = nullptr;
        }
    }
    QString archivo_;

    static bool instalar(CapaPtr &actual, CapaPtr nueva, int primero, int ultimo) {
        if (!nueva->salida() || !nueva->item)
            return false;
        int canal = actual && actual->enCanal() ? actual->canal : -1;
        for (int i = primero; canal < 0 && i <= ultimo; ++i) {
            OBSSourceAutoRelease ocupada = obs_get_output_source(i);
            if (!ocupada)
                canal = i;
        }
        if (canal < 0)
            return false;
        nueva->canal = canal;
        obs_set_output_source(canal, nueva->salida());
        if (!nueva->enCanal())
            return false;
        actual = std::move(nueva);
        return true;
    }

    static void caja(obs_sceneitem_t *item, float x, float y, float ancho, float alto, obs_bounds_type tipo) {
        vec2 posicion{}, area{};
        vec2_set(&posicion, x, y);
        vec2_set(&area, ancho, alto);
        obs_sceneitem_defer_update_begin(item);
        obs_sceneitem_set_alignment(item, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
        obs_sceneitem_set_pos(item, &posicion);
        obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
        obs_sceneitem_set_bounds_type(item, tipo);
        obs_sceneitem_set_bounds(item, &area);
        obs_sceneitem_defer_update_end(item);
        obs_sceneitem_force_update_transform(item);
    }

    static bool encuadrar(Capa &c, bool grafico) {
        obs_video_info info{};
        if (!obs_get_video_info(&info) || !info.base_width || !info.base_height)
            return false;
        const uint32_t w = grafico ? 0 : obs_source_get_width(c.fuente),
                       h = grafico ? 0 : obs_source_get_height(c.fuente);
        if (c.ancho == info.base_width && c.alto == info.base_height && w == c.mediaW && h == c.mediaH)
            return true;
        c.mediaW = w;
        c.mediaH = h;
        c.ancho = info.base_width;
        c.alto = info.base_height;
        if (grafico) {
            if (c.ancho != 1920 || c.alto != 1080 || obs_sceneitem_get_bounds_type(c.item) != OBS_BOUNDS_NONE)
                caja(c.item, 0, 0, c.ancho, c.alto, OBS_BOUNDS_STRETCH);
        } else {
            caja(c.fondo, 0, 0, c.ancho, c.alto, OBS_BOUNDS_STRETCH);
            const bool vertical = w && h && w < h;
            const float panel =
                c.camara ? (vertical ? c.ancho - qBound(.28f * c.ancho, float(c.alto) * w / h, .55f * c.ancho)
                                     : .39f * c.ancho)
                         : 0.f;
            if (c.camara) {
                caja(c.camara, 0, 0, panel, c.alto, OBS_BOUNDS_SCALE_OUTER);
                obs_sceneitem_set_bounds_crop(c.camara, true);
            }
            caja(c.item, panel, 0, c.ancho - panel, c.alto, OBS_BOUNDS_SCALE_INNER);
        }
        return true;
    }

    static OBSSourceAutoRelease medio(const QString &ruta, bool bucle) {
        OBSDataAutoRelease opts = obs_data_create();
        obs_data_set_string(opts, "local_file", ruta.toUtf8().constData());
        obs_data_set_bool(opts, "is_local_file", true);
        obs_data_set_bool(opts, "looping", bucle);
        obs_data_set_bool(opts, "log_changes", false);
        obs_data_set_bool(opts, "restart_on_activate", true);
        obs_data_set_bool(opts, "close_when_inactive", bucle);
        obs_data_set_bool(opts, "clear_on_media_end", true);
        return obs_source_create_private("ffmpeg_source", bucle ? "Música del productor" : "Película del productor",
                                         opts);
    }

    static void monitorizar(obs_source_t *s, bool monitor) {
        obs_source_set_audio_mixers(s, 1);
        obs_source_set_monitoring_type(s, monitor ? OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT : OBS_MONITORING_TYPE_NONE);
    }

  public:
    // Register in obs_module_load. The mirror only draws an existing input. It does not activate
    // the original capture device or participate in the camera's audio graph.
    static void registrar() {
        obs_source_info tipo{};
        tipo.id = espejoId;
        tipo.type = OBS_SOURCE_TYPE_INPUT;
        tipo.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED | OBS_SOURCE_SRGB;
        tipo.get_name = [](void *) { return "Espejo de cámara del productor"; };
        tipo.create = [](obs_data_t *opts, obs_source_t *self) -> void * {
            if (!obs_obj_is_private(self))
                return nullptr;
            return obs_get_source_by_uuid(obs_data_get_string(opts, "uuid"));
        };
        tipo.destroy = [](void *p) { obs_source_release(static_cast<obs_source_t *>(p)); };
        tipo.get_width = [](void *p) { return obs_source_get_width(static_cast<obs_source_t *>(p)); };
        tipo.get_height = [](void *p) { return obs_source_get_height(static_cast<obs_source_t *>(p)); };
        tipo.video_render = [](void *p, gs_effect_t *) {
            auto *src = static_cast<obs_source_t *>(p);
            if (!obs_source_removed(src) && obs_source_showing(src))
                obs_source_video_render(src);
        };
        tipo.video_get_color_space = [](void *p, size_t n, const gs_color_space *espacios) {
            return obs_source_get_color_space(static_cast<obs_source_t *>(p), n, espacios);
        };
        obs_register_source(&tipo);
    }

    // An inactive input can decode its first frame without joining the audio or video output.
    void preparar(const QString &path) {
        if (path.isEmpty() || archivo_ == path || video_)
            return;
        liberarPausa();
        archivo_ = path;
        preparado_ = nullptr;
        if (!QFileInfo(path).isFile())
            return;
        preparado_ = medio(path, false);
        if (preparado_ && obs_obj_invalid(preparado_))
            preparado_ = nullptr;
    }
    bool video(const QString &path, bool duo, obs_source_t *camera, bool monitor, bool foto=false) {
        ajustar();
        if (!QFileInfo(path).isFile() ||
            (duo && (!camera || !obs_source_showing(camera) || obs_source_removed(camera))))
            return false;
        auto c = std::make_unique<Capa>("Plano del productor");
        if (!c->escena)
            return false;
        c->ruta = path;
        c->foto = foto;
        if (foto) {
            OBSDataAutoRelease opts = obs_data_create();
            obs_data_set_string(opts, "file", path.toUtf8().constData());
            obs_data_set_bool(opts, "unload", false);
            c->fuente = obs_source_create_private("image_source", "Imagen del productor", opts);
        } else if (video_ && video_->ruta == path)
            c->fuente = obs_source_get_ref(video_->fuente);
        else if (retenido_ && archivo_ == path)
            c->fuente = obs_source_get_ref(retenido_);
        else if (preparado_ && archivo_ == path)
            c->fuente = obs_source_get_ref(preparado_);
        else
            c->fuente = medio(path, false);
        if (!c->fuente || obs_obj_invalid(c->fuente))
            return false;
        if (!foto && !obs_source_active(c->fuente))
            obs_source_show_preloaded_video(c->fuente);

        OBSDataAutoRelease negro = obs_data_create();
        obs_data_set_int(negro, "width", 16);
        obs_data_set_int(negro, "height", 16);
        obs_data_set_int(negro, "color", 0xff000000U);
        const char *tipoColor = obs_get_latest_input_type_id("color_source");
        if (!tipoColor)
            return false;
        OBSSourceAutoRelease fondo = obs_source_create_private(tipoColor, "Fondo del productor", negro);
        if (obs_obj_invalid(fondo) || !(c->fondo = obs_scene_add(c->escena, fondo)))
            return false;
        if (duo) {
            OBSDataAutoRelease opts = obs_data_create();
            obs_data_set_string(opts, "uuid", obs_source_get_uuid(camera));
            OBSSourceAutoRelease espejo = obs_source_create_private(espejoId, "Imagen de cámara", opts);
            if (obs_obj_invalid(espejo) || !(c->camara = obs_scene_add(c->escena, espejo)))
                return false;
        }
        c->item = obs_scene_add(c->escena, c->fuente);
        if (!foto && (!video_ || video_->fuente.Get() != c->fuente.Get()))
            monitorizar(c->fuente, monitor);
        if (!c->item || !encuadrar(*c, false) || !instalar(video_, std::move(c), 16, 35))
            return false;
        if (!foto) monitorizar(video_->fuente, monitor);
        const bool continuar = retenido_ && video_->fuente.Get() == retenido_.Get();
        liberarPausa();
        if (continuar)
            obs_source_media_play_pause(video_->fuente, false);
        return true;
    }

    bool musica(const QString &path, float gain, bool monitor, bool repetir = true) {
        ajustar();
        if (!QFileInfo(path).isFile())
            return false;
        if (!musica_ || musica_->ruta != path || musica_->bucle != repetir) {
            auto c = std::make_unique<Capa>("Pista del productor");
            c->ruta = path;
            c->bucle = repetir;
            c->fuente = medio(path, repetir);
            if (!c->escena || obs_obj_invalid(c->fuente))
                return false;
            c->item = obs_scene_add(c->escena, c->fuente);
            if (!c->item)
                return false;
            // Off-canvas, but visible to the audio mixer even when the file has album art.
            caja(c->item, -8, -8, 1, 1, OBS_BOUNDS_STRETCH);
            obs_source_set_volume(c->fuente, qBound(0.f, gain, 1.f));
            monitorizar(c->fuente, monitor);
            if (!instalar(musica_, std::move(c), 8, 15))
                return false;
        } else {
            obs_source_set_volume(musica_->fuente, qBound(0.f, gain, 1.f));
            monitorizar(musica_->fuente, monitor);
        }
        return true;
    }

    // The renderer is private and muted. Send data to that instance only, never to public browser sources.
    static bool entregar(Capa &c, const QString &consulta) {
        auto *handler = obs_source_get_proc_handler(c.fuente);
        if (!handler)
            return false;
        const auto data = QJsonDocument(QJsonObject{{"params", consulta}}).toJson(QJsonDocument::Compact);
        calldata_t cd;
        calldata_init(&cd);
        calldata_set_string(&cd, "eventName", "tchurchProductorGrafico");
        calldata_set_string(&cd, "jsonString", data.constData());
        const auto ok = proc_handler_call(handler, "javascript_event", &cd);
        calldata_free(&cd);
        return ok;
    }
    bool graficos(const QString &url) {
        ajustar();
        const bool clear = url == "about:blank";
        if (clear && !graficos_)
            return true;
        QUrl local(url);
        if (!clear) {
            if (local.host().compare("localhost", Qt::CaseInsensitive) == 0)
                local.setHost({});
            if (!local.isLocalFile() || !local.host().isEmpty() || !QFileInfo(local.toLocalFile()).isFile())
                return false;
        }
        OBSDataAutoRelease opts = obs_data_create();
        if (graficos_) {
            if (graficos_->carga.isValid() && graficos_->carga.elapsed() >= 850 &&
                entregar(*graficos_, clear ? QString() : local.query(QUrl::FullyEncoded)))
                return true;
            // A click during first load is rendered through the original URL path.
            if (clear) {
                quitarGraficos();
                return true;
            }
            obs_data_set_string(opts, "url", local.toEncoded().constData());
            obs_source_update(graficos_->fuente, opts);
            graficos_->carga.start();
            return true;
        }
        auto c = std::make_unique<Capa>("Gráficos del productor");
        c->ruta = url;
        c->carga.start();
        obs_data_set_string(opts, "url", local.toEncoded().constData());
        obs_data_set_int(opts, "width", 1920);
        obs_data_set_int(opts, "height", 1080);
        obs_data_set_bool(opts, "reroute_audio", true);
        obs_data_set_string(opts, "css", "body { background-color: transparent; margin: 0; overflow: hidden; }");
        c->fuente = obs_source_create_private("browser_source", "Gráfico del productor", opts);
        if (!c->escena || obs_obj_invalid(c->fuente))
            return false;
        obs_source_set_muted(c->fuente, true);
        c->item = obs_scene_add(c->escena, c->fuente);
        return c->item && encuadrar(*c, true) && instalar(graficos_, std::move(c), 36, 54);
    }

    void ajustar() {
        if (video_ && !video_->enCanal())
            quitarVideo();
        if (musica_ && !musica_->enCanal())
            quitarMusica();
        if (graficos_ && !graficos_->enCanal())
            quitarGraficos();
        if (video_)
            encuadrar(*video_, false);
        if (graficos_)
            encuadrar(*graficos_, true);
    }
    void volverAlConductor() {
        if (!video_)
            return;
        if (video_->foto) { quitarVideo(); return; }
        liberarPausa();
        auto *v = video_->fuente.Get();
        const auto estado = obs_source_media_get_state(v);
        if (video_->enCanal() && obs_source_active(v) &&
            (estado == OBS_MEDIA_STATE_PAUSED || estado == OBS_MEDIA_STATE_PLAYING)) {
            obs_source_media_play_pause(v, true);
            obs_source_set_monitoring_type(v, OBS_MONITORING_TYPE_NONE);
            retenido_ = obs_source_get_ref(v);
            obs_source_inc_active(retenido_);
        }
        video_.reset();
    }
    void quitarVideo() {
        liberarPausa();
        video_.reset();
    }
    void quitarMusica() {
        musica_.reset();
    }
    void quitarGraficos() {
        graficos_.reset();
    }
    void cerrar(bool conservarPlano=false) {
        archivo_.clear();
        preparado_ = nullptr;
        quitarGraficos();
        if (!conservarPlano) quitarVideo();
        quitarMusica();
    }
    ~NormalBus() {
        cerrar();
    }
    QString rutaEnPantalla() const {return video_ && video_->enCanal() ? video_->ruta : QString{};}
    bool imagen() const { return video_ && video_->foto; }
    obs_source_t *pelicula() const {
        return video_ && !video_->foto ? video_->fuente.Get() : nullptr;
    }
    obs_source_t *pista() const {
        return musica_ ? musica_->fuente.Get() : nullptr;
    }
    obs_source_t *grafico() const {
        return graficos_ ? graficos_->fuente.Get() : nullptr;
    }
    obs_source_t *plano() const {
        return video_ ? video_->salida() : nullptr;
    }
    bool enDuo() const {
        return video_ && video_->camara;
    }
};
} // namespace productor
