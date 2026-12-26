from dataclasses import dataclass
import os
import shutil
import string
import xml.etree.ElementTree as ET
from typing import List

DOCS_PATH = 'doc_out/xml'
SOURCE_HELP_PATH = 'help'
OUTPUT_PATH = '_build/help'
API_PATH = os.path.join(OUTPUT_PATH, 'api')
PAGE_WIDTH = 78


@dataclass(frozen=True)
class Param:
  type: str
  name: str
  description: str


@dataclass(frozen=True)
class Function:
  description: str
  type: str
  name: str
  params: List[Param]
  return_desc: str


@dataclass(frozen=True)
class Constant:
  name: str
  value: str


@dataclass(frozen=True)
class File:
  description: str
  constants: List[Constant]
  functions: List[Function]

  def __bool__(self):
    return bool(self.description) or bool(self.constants) or bool(self.functions)


def parameter_signature(param):
  if param.type == 'float':
    return f'{param.name}#'
  if param.type == 'string':
    return f'{param.name}$'
  if param.type in ('int', 'bool'):
    return param.name
  if param.type == 'Ptr':
    return f'{param.name}:Ptr'
  if param.type == 'Memblock':
    return f'{param.name}:Memblock'
  return f'{param.name}:{param.type}'


def function_signature(func):
  params = ', '.join(parameter_signature(param) for param in func.params)
  if func.type == 'void':
    return f'{func.name} {params}' if params else func.name
  if func.type in ('int', 'bool'):
    suffix = ''
  elif func.type == 'float':
    suffix = '#'
  elif func.type == 'string':
    suffix = '$'
  elif func.type == 'Ptr':
    suffix = ':Ptr'
  elif func.type == 'Memblock':
    suffix = ':Memblock'
  else:
    suffix = f':{func.type}'
  return f'{func.name}{suffix}({params})'


def constant_signature(constant):
  if constant.value:
    return f'{constant.name} = {constant.value}'
  return constant.name


def normalize_whitespace(text):
  return ' '.join((text or '').split())


def tokenize_markup(text):
  tokens = []
  length = len(text)
  i = 0
  while i < length:
    if text[i].isspace():
      i += 1
      continue
    if text[i] == '[':
      close_bracket = text.find('](', i + 1)
      if close_bracket != -1:
        close_paren = text.find(')', close_bracket + 2)
        if close_paren != -1:
          end = close_paren + 1
          while end < length and not text[end].isspace():
            end += 1
          tokens.append(text[i:end])
          i = end
          continue
    if text[i] == '`':
      close_tick = text.find('`', i + 1)
      if close_tick != -1:
        end = close_tick + 1
        while end < length and not text[end].isspace():
          end += 1
        tokens.append(text[i:end])
        i = end
        continue
    start = i
    while i < length and not text[i].isspace():
      i += 1
    tokens.append(text[start:i])
  return tokens


def wrap_markup(text, initial_indent='', subsequent_indent=''):
  tokens = tokenize_markup(normalize_whitespace(text))
  if not tokens:
    return [initial_indent.rstrip()] if initial_indent else []
  lines = []
  line = initial_indent
  has_content = False
  for token in tokens:
    separator = '' if (not line or line.endswith(' ')) else ' '
    candidate = line + separator + token
    if has_content and len(candidate) > PAGE_WIDTH:
      lines.append(line.rstrip())
      line = subsequent_indent + token
    else:
      line = candidate
    has_content = True
  lines.append(line.rstrip())
  return lines


def add_paragraph(lines, text):
  normalized = normalize_whitespace(text)
  if normalized:
    lines.extend(wrap_markup(normalized))
    lines.append('')


def add_list_item(lines, text):
  lines.extend(wrap_markup(text, '- ', '  '))


def module_page(module, file, module_files, function_files):
  module_name = module.capitalize()
  lines = []
  lines.extend(wrap_markup(
    f'[Home](../home.md) > [Command Reference](main.md) > {module_name}',
    subsequent_indent='  '
  ))
  lines.append('')

  add_paragraph(lines, file.description)

  if file.constants:
    lines.append('# Constants')
    lines.append('')
    for constant in file.constants:
      add_list_item(lines, constant_signature(constant))
    lines.append('')

  if file.functions:
    lines.append('# Functions')
    lines.append('')
    for func in file.functions:
      target = function_files[(module, func.name)]
      add_list_item(lines, f'[{function_signature(func)}]({target})')
    lines.append('')

  return '\n'.join(lines).rstrip() + '\n'


def function_page(module, func, module_files, function_file):
  module_name = module.capitalize()
  lines = []
  breadcrumb = (
    f'[Home](../home.md) > '
    f'[Command Reference](main.md) > '
    f'[{module_name}]({module_files[module]}) > '
    f'{func.name}'
  )
  lines.append(breadcrumb)
  lines.append('')
  lines.append('```')
  lines.append(function_signature(func))
  lines.append('```')
  lines.append('')

  add_paragraph(lines, func.description)

  if func.params:
    lines.append('# Parameters')
    lines.append('')
    for param in func.params:
      description = normalize_whitespace(param.description)
      item = f'`{parameter_signature(param)}`'
      if description:
        item += f': {description}'
      add_list_item(lines, item)
    lines.append('')

  return_desc = normalize_whitespace(func.return_desc)
  if func.type != 'void' and return_desc:
    lines.append('# Returns')
    lines.append('')
    add_paragraph(lines, return_desc)

  return '\n'.join(lines).rstrip() + '\n'


def command_reference_page(modules, module_files):
  lines = []
  lines.extend(wrap_markup('[Home](../home.md) > Command Reference', subsequent_indent='  '))
  lines.append('')
  lines.append('# Modules')
  lines.append('')
  for module, _ in modules:
    add_list_item(lines, f'[{module.capitalize()}]({module_files[module]})')
  return '\n'.join(lines).rstrip() + '\n'


def command_index_page(modules, module_files, function_files):
  entries = {}
  for module, file in modules:
    for constant in file.constants:
      letter = constant.name[0].upper()
      entries.setdefault(letter, []).append((constant.name, module_files[module]))
    for func in file.functions:
      letter = func.name[0].upper()
      entries.setdefault(letter, []).append(
        (func.name, function_files[(module, func.name)])
      )

  lines = []
  lines.extend(wrap_markup('[Home](../home.md) > Command Index', subsequent_indent='  '))
  lines.append('')
  for letter in string.ascii_uppercase:
    letter_entries = entries.get(letter, [])
    if not letter_entries:
      continue
    lines.append(letter)
    lines.append('')
    letter_entries.sort(key=lambda item: (item[0].lower(), item[0]))
    for name, target in letter_entries:
      add_list_item(lines, f'[{name}]({target})')
    lines.append('')
  return '\n'.join(lines).rstrip() + '\n'


def write_text(path, content):
  with open(path, mode='w', encoding='utf-8', newline='\n') as f:
    f.write(content)


def clean_old_output():
  if os.path.isdir(OUTPUT_PATH):
    shutil.rmtree(OUTPUT_PATH)
  os.makedirs(OUTPUT_PATH, exist_ok=True)


def copy_static_docs():
  shutil.copyfile(os.path.join(SOURCE_HELP_PATH, 'home.md'),
                  os.path.join(OUTPUT_PATH, 'home.md'))
  lang_source = os.path.join(SOURCE_HELP_PATH, 'lang')
  if os.path.isdir(lang_source):
    shutil.copytree(lang_source, os.path.join(OUTPUT_PATH, 'lang'))


def main():
  clean_old_output()
  copy_static_docs()
  os.makedirs(API_PATH, exist_ok=True)

  modules = []
  for header in headers_to_parse():
    module = os.path.basename(header[:header.find('_8h.xml')]).lower()
    file = parse_file(header)
    if not file:
      continue
    modules.append((module, file))
  modules.sort(key=lambda item: item[0])

  module_files = {}
  for i, (module, _) in enumerate(modules, 1):
    module_files[module] = f'm{i:07d}.md'

  all_functions = []
  for module, file in modules:
    for func in file.functions:
      all_functions.append((module, func))
  all_functions.sort(key=lambda item: item[1].name)

  function_files = {}
  for i, (module, func) in enumerate(all_functions, 1):
    function_files[(module, func.name)] = f'f{i:07d}.md'

  write_text(os.path.join(API_PATH, 'main.md'),
             command_reference_page(modules, module_files))
  write_text(os.path.join(API_PATH, 'index.md'),
             command_index_page(modules, module_files, function_files))
  for module, file in modules:
    write_text(
      os.path.join(API_PATH, module_files[module]),
      module_page(module, file, module_files, function_files)
    )
    for func in file.functions:
      filename = function_files[(module, func.name)]
      write_text(
        os.path.join(API_PATH, filename),
        function_page(module, func, module_files, filename)
      )

  symbols = []
  for module, file in modules:
    for constant in file.constants:
      symbols.append((constant.name, constant_signature(constant),
                      f'api/{module_files[module]}'))
    for func in file.functions:
      symbols.append((func.name, function_signature(func),
                      f'api/{function_files[(module, func.name)]}'))
  symbols.sort(key=lambda item: item[0])

  symbol_lines = ['\t'.join(entry) for entry in symbols]
  write_text(os.path.join(API_PATH, 'symbols.txt'), '\n'.join(symbol_lines) + '\n')


# -------------------------------------
# XML Parsing
# -------------------------------------

def headers_to_parse():
  return sorted([os.path.join(DOCS_PATH, f) for f in os.listdir(DOCS_PATH) if f.endswith('_8h.xml') and f != 'common_8h.xml'])


def parse_file(filename):
  root = ET.parse(filename).getroot()
  desc = ''
  desc_node = root.find('./compounddef/detaileddescription/para')
  if desc_node is not None and desc_node.text:
    desc = desc_node.text.strip()

  constants = []
  for definition in root.findall('./compounddef/sectiondef/memberdef[@kind="define"]'):
    name_node = definition.find('./name')
    if name_node is None or not name_node.text:
      continue
    initializer_node = definition.find('./initializer')
    value = normalize_whitespace(initializer_node.text if initializer_node is not None else '')
    constants.append(Constant(name=name_node.text.strip(), value=value))
  constants.sort(key=lambda constant: constant.name)

  funcs = sorted(
    [parse_function(f) for f in root.findall('./compounddef/sectiondef/memberdef[@kind="function"]')],
    key=lambda x: x.name
  )
  return File(description=desc, constants=constants, functions=funcs)


def parse_function(func):
  params = []
  parameteritems = func.findall('./detaileddescription/para/parameterlist[@kind="param"]/parameteritem')
  for p in func.findall('./param'):
    if p.find('./declname') is None:
      continue
    params.append(parse_param(p, parameteritems))
  return Function(
    description=func.find('./detaileddescription/para').text.strip() if func.find('./detaileddescription/para') is not None else '',
    type=parse_type((func.find('./type/ref') if func.find('./type/ref') is not None else func.find('./type')).text),
    name=func.find('./name').text,
    params=params,
    return_desc=func.find('./detaileddescription/para/simplesect[@kind="return"]/para').text.strip() if func.find('./detaileddescription/para/simplesect[@kind="return"]/para') is not None else '',
  )


def parse_param(param, parameteritems):
  name = param.find('./declname').text
  description = ''
  for item in parameteritems:
    if item.find('./parameternamelist/parametername').text == name:
      description = item.find('./parameterdescription/para').text.strip()
      break
  return Param(
    type=parse_type((param.find('./type/ref') if param.find('./type/ref') is not None else param.find('./type')).text),
    name=name,
    description=description
  )


def parse_type(type):
  if type is None:
    return 'None'
  type = type.strip()
  type = type.replace('EXPORT ', '').replace(' CALL', '').replace('CALL', '').replace('const ', '').strip()
  is_pointer = type.endswith('*')
  if is_pointer:
    base = type[:-1].strip()
  else:
    base = type
  if is_pointer and base == 'void':
    return 'int'
  if base == 'bool_t':
    return 'bool'
  if base == 'bool':
    return 'bool'
  if base == 'int' or base == 'Channel':
    return 'int'
  if base == 'float':
    return 'float'
  if base == 'void':
    return 'void'
  if base == 'char':
    return 'string'
  # Built-in engine handles are exposed to SteelBasic as plain integers.
  if base in ('Memblock', 'ICameraSceneNode', 'ITexture', 'ISceneNode',
              'SMaterial', 'IGUIElement', 'IGUIFont', 'Font',
              'ILightSceneNode', 'IMesh', 'IImage', 'IMeshBuffer',
              'IMeshSceneNode', 'Sound', 'IBillboardSceneNode',
              'IParticleSystemSceneNode', 'ITerrainSceneNode', 'CSGBuilder',
              'Shader'):
    return 'int'
  if is_pointer:
    return 'int'
  return type


if __name__ == '__main__':
  main()
