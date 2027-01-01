# Regenerates ../webpage.h from page.html. Run it after editing the page.
import pathlib, re, sys
# Versao unica: painel e servidor tem que bater, senao o painel
# recarrega em loop e as listas nunca terminam de carregar.
_here = pathlib.Path(__file__).parent
_cloud = (_here.parent / 'cloud.h').read_text(encoding='utf-8')
_page = (_here / 'page.html').read_text(encoding='utf-8')
_sv = re.search(r'#define AUTOSYNC_VERSION "([0-9.]+)"', _cloud)
_pv = re.search(r"PANEL_VERSION='v([0-9.]+)'", _page)
if not _sv or not _pv or _sv.group(1) != _pv.group(1):
    sys.exit('VERSAO DIVERGENTE: cloud.h=%s painel=%s' % (
        _sv.group(1) if _sv else '?', _pv.group(1) if _pv else '?'))
here = pathlib.Path(__file__).parent
lines = (here / 'page.html').read_text(encoding='utf-8').split('\n')
esc = lambda l: l.replace('\\', '\\\\').replace('"', '\\"').replace('??', '?\\?')
(here.parent / 'webpage.h').write_text(
    'static const char g_webui_html[] =\n' + ''.join('"%s\\n"\n' % esc(l) for l in lines if l) + ';\n',
    encoding='utf-8')
