<script setup>
import { ref, computed, onMounted, onUnmounted, watch } from 'vue'

const sessionKey = 'bigwall-auth-session'
const account = ref(null)
const authMode = ref('login')
const authUsername = ref('')
const authPassword = ref('')
const authError = ref('')
const authNotice = ref('')
const authBusy = ref(false)
const checkingSession = ref(true)
let session = null
let expiryTimer

const authErrors = {
  invalid_credentials: '用户名或密码错误。',
  invalid_credentials_payload: '账户服务拒绝了提交的数据，请刷新页面后重试。',
  username_taken: '这个用户名已被注册。',
}

async function authRequest(path, options = {}) {
  const { method = 'GET', credentials, token } = options
  const headers = {}
  if (credentials) headers['Content-Type'] = 'application/json'
  if (token) headers.Authorization = 'Bearer ' + token
  const response = await fetch('/api/auth/' + path, {
    method,
    headers,
    body: credentials ? JSON.stringify(credentials) : undefined,
  })
  if (response.status === 204) return
  const data = await response.json().catch(() => null)
  if (!response.ok) {
    const error = new Error(authErrors[data?.error] || '账户服务暂时不可用，请稍后重试。')
    error.status = response.status
    throw error
  }
  if (!data?.user) throw new Error('账户服务返回了无效响应。')
  return data
}

function clearSession() {
  window.clearTimeout(expiryTimer)
  account.value = null
  session = null
  try {
    sessionStorage.removeItem(sessionKey)
  } catch {
    // The browser may have disabled storage.
  }
}

function useSession(user, currentSession) {
  session = currentSession
  account.value = user
  window.clearTimeout(expiryTimer)
  expiryTimer = window.setTimeout(() => {
    clearSession()
    authNotice.value = '登录已过期，请重新登录。'
  }, Math.max(0, currentSession.expiresAt - Date.now()))
}

onMounted(async () => {
  try {
    let saved
    try {
      saved = JSON.parse(sessionStorage.getItem(sessionKey) || 'null')
    } catch {
      clearSession()
    }
    if (!saved) return
    if (typeof saved.token !== 'string' || !Number.isFinite(saved.expiresAt) ||
        saved.expiresAt <= Date.now()) {
      clearSession()
      return
    }
    const { user } = await authRequest('me', { token: saved.token })
    useSession(user, saved)
  } catch (error) {
    if (error.status === 401) {
      clearSession()
      authNotice.value = '登录已过期，请重新登录。'
    } else {
      authError.value = '无法验证登录状态，请确认后端服务已启动。'
    }
  } finally {
    checkingSession.value = false
  }
})

onUnmounted(() => window.clearTimeout(expiryTimer))

function switchAuthMode() {
  authMode.value = authMode.value === 'login' ? 'register' : 'login'
  authPassword.value = ''
  authError.value = ''
  authNotice.value = ''
}

async function submitAuth() {
  if (authBusy.value) return
  authError.value = ''
  authNotice.value = ''
  const mode = authMode.value
  const username = authUsername.value.trim()
  const password = authPassword.value
  const encoder = new TextEncoder()
  const passwordBytes = encoder.encode(password).length
  if (mode === 'register' && !/^[A-Za-z0-9_-]{3,32}$/.test(username)) {
    authError.value = '用户名需为 3～32 位，只能使用英文字母、数字、下划线或连字符，例如 student_01。'
    return
  }
  if (!username || encoder.encode(username).length > 128 || username.includes('\0')) {
    authError.value = '请输入注册时使用的用户名。'
    return
  }
  if (mode === 'register' && passwordBytes < 8) {
    authError.value = `密码至少需要 8 个 UTF-8 字节，当前为 ${passwordBytes} 个字节。`
    return
  }
  if (passwordBytes > 128) {
    authError.value = `密码最多允许 128 个 UTF-8 字节，当前为 ${passwordBytes} 个字节。`
    return
  }
  authBusy.value = true
  try {
    const data = await authRequest(mode, {
      method: 'POST',
      credentials: { username, password },
    })
    authPassword.value = ''
    if (mode === 'register') {
      authMode.value = 'login'
      authNotice.value = '注册成功，请登录。'
      return
    }
    if (typeof data.token !== 'string' || !Number.isFinite(data.expires_in) || data.expires_in <= 0) {
      throw new Error('账户服务返回了无效会话。')
    }
    const nextSession = { token: data.token, expiresAt: Date.now() + data.expires_in * 1000 }
    try {
      sessionStorage.setItem(sessionKey, JSON.stringify(nextSession))
    } catch {
      // Keep the session in memory when storage is unavailable.
    }
    useSession(data.user, nextSession)
  } catch (error) {
    authError.value = error instanceof TypeError ? '无法连接后端，请确认服务已启动。' : error.message
  } finally {
    authBusy.value = false
  }
}

async function signOut() {
  if (authBusy.value || !session) return
  authBusy.value = true
  authError.value = ''
  try {
    await authRequest('logout', { method: 'POST', token: session.token })
    clearSession()
  } catch (error) {
    if (error.status === 401) clearSession()
    else info('退出失败，请检查后端连接后重试。', true)
  } finally {
    authBusy.value = false
  }
}

const sections = ['队友招募', '意见反馈', '招新信息', '摸鱼妙招', '我的']
const section = ref('队友招募')
const page = ref(null)
const user = computed(() => account.value)
const isAdmin = computed(() => user.value?.role === 'admin')
const competitions = ref([])
const competitionId = ref(null)
const showCustom = ref(false)
const customName = ref('')
const mode = ref('team')
const browseMode = ref('teams')
const title = ref('')
const introduction = ref('')
const expectation = ref('')
const contactAllowed = ref(false)
const editingPost = ref(null)
const myPosts = ref([])
const publicPosts = ref([])
const contacts = ref([])
const myRequests = ref([])
const profile = ref({ nickname: '', bio: '' })
const myTab = ref('account')
const reviewPosts = ref([])
const reviewCompetitions = ref([])
const adminTab = ref('posts')
const adminCompetitionFilter = ref('all')
const selectedPost = ref(null)
const selectedReviewPost = ref(null)
const contactText = ref('')
const busy = ref(false)
const initializing = ref(false)
const notice = ref('')
const error = ref(false)
let browseRequest = 0

const currentCompetition = computed(() => competitions.value.find(c => c.id === competitionId.value))
const formCompetitionName = computed(() =>
  editingPost.value?.competition ?? currentCompetition.value?.name ?? '请选择赛事类型'
)
const statusText = status => ({
  pending: '待审核', approved: '审核通过', rejected: '已打回',
  withdrawn: '已撤回', deleted: '已删除',
}[status] || '状态未知')
const isActivePost = post => ['pending', 'approved', 'rejected'].includes(post.status)
const activeMyPosts = computed(() => myPosts.value.filter(isActivePost))
const hasActivePosts = computed(() => activeMyPosts.value.length > 0)
const isCompetitionOccupied = c => activeMyPosts.value.some(post =>
  post.competition_id === c.id || post.competition === c.name
)
const availableCompetitions = computed(() => competitions.value.filter(c => !isCompetitionOccupied(c)))
const filteredPosts = computed(() => publicPosts.value.filter(post =>
  post.type === (browseMode.value === 'teams' ? 'member' : 'team')
))
const reviewCompetitionNames = computed(() => [...new Set(reviewPosts.value.map(post => post.competition))])
const filteredReviewPosts = computed(() => reviewPosts.value.filter(post =>
  adminCompetitionFilter.value === 'all' || post.competition === adminCompetitionFilter.value
))

const businessErrors = {
  competition_occupied: '同一赛事已有有效帖子。请修改打回的原帖，或先撤回或删除旧帖。',
  invalid_competition: '请选择已通过审核的赛事。',
  competition_exists_or_pending: '该赛事已存在或已在审核中。',
  competition_not_reviewable: '该赛事申请已处理，请刷新列表。',
  invalid_recruitment_post: '请核对招募表单中的赛事和内容。',
  recruitment_post_not_found: '帖子已变动，请刷新列表后重试。',
  post_not_reviewable: '帖子已变动或赛事还未通过审核，请刷新列表。',
  invalid_profile: '请输入昵称，并检查个人简介长度。',
  invalid_contact_message: '请输入联系内容，并检查长度。',
  contact_unavailable: '这条帖子目前无法接收站内联系。',
  admin_required: '当前账户没有审核权限。',
}

function info(message, isError = false) {
  notice.value = message
  error.value = isError
}

function clearNotice() {
  info('')
}

function dateText(value) {
  return value ? new Date(value).toLocaleString('zh-CN') : ''
}

async function request(path, method = 'GET', data) {
  const currentSession = session
  if (!currentSession) throw new Error('请先登录。')
  const headers = { Authorization: 'Bearer ' + currentSession.token }
  if (data) headers['Content-Type'] = 'application/json'
  let response
  try {
    response = await fetch(path, {
      method,
      headers,
      body: data ? JSON.stringify(data) : undefined,
    })
  } catch {
    throw new Error('无法连接后端，请检查服务是否已启动。')
  }
  if (session !== currentSession) throw new Error('会话已变更。')
  if (response.status === 401) {
    clearSession()
    authNotice.value = '登录已过期，请重新登录。'
    throw new Error(authNotice.value)
  }
  if (response.status === 204) return
  const body = await response.json().catch(() => null)
  if (session !== currentSession) throw new Error('会话已变更。')
  if (!response.ok || !body) {
    throw new Error(businessErrors[body?.error] || `服务请求失败（HTTP ${response.status}）。`)
  }
  return body
}

async function execute(action, successMessage = '') {
  const activeSession = session
  if (!activeSession || busy.value) return
  busy.value = true
  clearNotice()
  try {
    await action()
    if (session === activeSession && successMessage) info(successMessage)
  } catch (e) {
    if (session === activeSession) info(e.message, true)
  } finally {
    if (session === activeSession) busy.value = false
  }
}

async function loadCompetitions() {
  competitions.value = await request('/api/competitions')
}

async function loadOwnPosts() {
  myPosts.value = await request('/api/me/posts')
}

async function loadMine() {
  const [posts, requests, messages] = await Promise.all([
    request('/api/me/posts'), request('/api/me/competition-requests'), request('/api/me/contacts'),
  ])
  myPosts.value = posts
  myRequests.value = requests
  contacts.value = messages
}

async function loadPublicPosts() {
  const id = competitionId.value
  const version = ++browseRequest
  publicPosts.value = []
  if (id == null) return
  const posts = await request(`/api/posts?competition_id=${id}`)
  if (version === browseRequest) publicPosts.value = posts
}

async function loadReviews() {
  const [posts, requests] = await Promise.all([
    request('/api/admin/posts'), request('/api/admin/competition-requests'),
  ])
  reviewPosts.value = posts
  reviewCompetitions.value = requests
  if (!reviewCompetitionNames.value.includes(adminCompetitionFilter.value)) {
    adminCompetitionFilter.value = 'all'
  }
}

function selectAvailableCompetition() {
  if (!availableCompetitions.value.some(c => c.id === competitionId.value)) {
    competitionId.value = availableCompetitions.value[0]?.id ?? null
  }
}

function resetPostForm() {
  editingPost.value = null
  mode.value = 'team'
  title.value = ''
  introduction.value = ''
  expectation.value = ''
  contactAllowed.value = false
}

async function enterRecruitment() {
  page.value = (isAdmin.value || hasActivePosts.value) ? 'browse' : 'publish'
  if (page.value === 'publish') selectAvailableCompetition()
  else {
    if (!currentCompetition.value) competitionId.value = competitions.value[0]?.id ?? null
    await loadPublicPosts()
  }
}

async function initialize() {
  const activeSession = session
  if (!activeSession || initializing.value) return
  initializing.value = true
  clearNotice()
  try {
    const [identity] = await Promise.all([request('/api/me'), loadOwnPosts(), loadCompetitions()])
    if (session !== activeSession) return
    account.value = identity
    profile.value = { nickname: identity.nickname, bio: identity.bio }
    if (isAdmin.value) {
      await loadReviews()
      section.value = '审核管理'
    } else {
      await enterRecruitment()
    }
  } catch (e) {
    if (session === activeSession) info(e.message, true)
  } finally {
    if (session === activeSession) initializing.value = false
  }
}

watch(() => account.value?.id, id => {
  section.value = '队友招募'
  page.value = null
  busy.value = false
  initializing.value = false
  competitions.value = []
  competitionId.value = null
  showCustom.value = false
  customName.value = ''
  myPosts.value = []
  publicPosts.value = []
  ++browseRequest
  myRequests.value = []
  contacts.value = []
  reviewPosts.value = []
  reviewCompetitions.value = []
  profile.value = { nickname: '', bio: '' }
  myTab.value = 'account'
  adminTab.value = 'posts'
  adminCompetitionFilter.value = 'all'
  selectedPost.value = null
  selectedReviewPost.value = null
  contactText.value = ''
  resetPostForm()
  clearNotice()
  if (id) initialize()
})

async function enterSection(name) {
  if (initializing.value || (name === '审核管理' && !isAdmin.value)) return
  await execute(async () => {
    selectedPost.value = null
    selectedReviewPost.value = null
    if (editingPost.value) resetPostForm()
    section.value = name
    if (name === '队友招募') {
      await Promise.all([loadOwnPosts(), loadCompetitions()])
      await enterRecruitment()
    } else if (name === '我的') await loadMine()
    else if (name === '审核管理') await loadReviews()
  })
}

function openMyTab(tab) {
  myTab.value = tab
  execute(loadMine)
}

function goPage(target) {
  return execute(async () => {
    selectedPost.value = null
    if (target === 'publish') {
      page.value = 'publish'
      selectAvailableCompetition()
    } else await enterRecruitment()
  })
}

function changeCompetition(id) {
  if (busy.value || editingPost.value) return
  const c = competitions.value.find(item => item.id === id)
  if (page.value === 'publish' && (!c || isCompetitionOccupied(c))) return
  competitionId.value = id
  if (page.value === 'browse') execute(loadPublicPosts)
}

function submitPost() {
  const editing = editingPost.value
  const chosen = currentCompetition.value
  const payload = {
    type: mode.value,
    title: title.value.trim(),
    introduction: introduction.value.trim(),
    expectation: expectation.value.trim(),
    contact_allowed: contactAllowed.value,
  }
  return execute(async () => {
    if (!payload.title || !payload.introduction || !payload.expectation) {
      throw new Error('请填写完整的招募信息。')
    }
    if (editing) {
      await request('/api/me/posts/' + editing.id, 'PATCH', payload)
      section.value = '我的'
      myTab.value = 'posts'
    } else {
      if (!chosen || isCompetitionOccupied(chosen)) throw new Error('请选择尚未发布的赛事。')
      const saved = await request('/api/posts', 'POST', { ...payload, competition_id: chosen.id })
      myPosts.value.unshift({ ...saved, ...payload, competition_id: chosen.id, competition: chosen.name })
      competitionId.value = chosen.id
      browseMode.value = payload.type === 'team' ? 'teams' : 'players'
      section.value = '队友招募'
      page.value = 'browse'
    }
    resetPostForm()
    await loadOwnPosts()
    if (!editing) await loadPublicPosts()
  }, editing ? '已重新提交审核。' : '帖子已提交审核。')
}

function submitCompetition() {
  return execute(async () => {
    const name = customName.value.trim()
    if (!name) throw new Error('请输入赛事名称。')
    await request('/api/competition-requests', 'POST', { name })
    customName.value = ''
    showCustom.value = false
  }, '赛事申请已提交，审核通过后即可选择该赛事。')
}

function startEditing(post) {
  if (busy.value || post.status !== 'rejected') return
  clearNotice()
  editingPost.value = post
  mode.value = post.type
  title.value = post.title
  introduction.value = post.introduction
  expectation.value = post.expectation
  contactAllowed.value = post.contact_allowed
  section.value = '队友招募'
  page.value = 'publish'
}

function cancelEdit() {
  resetPostForm()
  enterSection('我的')
}

function deletePost(id) {
  if (busy.value || !confirm('确定删除？删除后可以重新发布相同赛事。')) return
  return execute(async () => {
    await request('/api/me/posts/' + id, 'DELETE')
    await loadOwnPosts()
  }, '已删除，对应赛事已释放。')
}

function withdrawPost(id) {
  if (busy.value || !confirm('确定撤回？撤回后可以重新发布相同赛事。')) return
  return execute(async () => {
    await request('/api/me/posts/' + id + '/withdraw', 'POST')
    await loadOwnPosts()
  }, '已撤回，对应赛事已释放。')
}

function saveProfile() {
  return execute(async () => {
    const identity = await request('/api/me', 'PATCH', profile.value)
    account.value = identity
    profile.value = { nickname: identity.nickname, bio: identity.bio }
  }, '资料已保存。')
}

function openPost(post) {
  contactText.value = ''
  selectedPost.value = post
}

function sendContact() {
  const post = selectedPost.value
  if (!post) return
  return execute(async () => {
    await request('/api/posts/' + post.id + '/contacts', 'POST', { content: contactText.value.trim() })
    if (selectedPost.value === post) selectedPost.value = null
    contactText.value = ''
  }, '联系信息已发送。')
}

function reviewPost(id, status) {
  return execute(async () => {
    await request('/api/admin/posts/' + id, 'PATCH', { status })
    selectedReviewPost.value = null
    await loadReviews()
  }, '招募审核已完成。')
}

function reviewCompetition(id, status) {
  return execute(async () => {
    await request('/api/admin/competition-requests/' + id, 'PATCH', { status })
    await Promise.all([loadReviews(), loadCompetitions()])
  }, '赛事审核已完成。')
}

</script>

<template>
  <main v-if="!account" class="auth-screen">
    <section class="auth-card">
      <h1>BigWall 大墙</h1>
      <p v-if="checkingSession" role="status">正在检查登录状态…</p>
      <form v-else @submit.prevent="submitAuth">
        <h2>{{ authMode === 'login' ? '登录后使用校园墙' : '注册账户' }}</h2>
        <label for="auth-username">用户名</label>
        <input id="auth-username" v-model="authUsername" autocomplete="username" required
          :maxlength="authMode === 'register' ? 32 : 128"
          :disabled="authBusy" />
        <label for="auth-password">密码</label>
        <input id="auth-password" v-model="authPassword" type="password" required
          :autocomplete="authMode === 'login' ? 'current-password' : 'new-password'"
          maxlength="128" :disabled="authBusy" />
        <p v-if="authMode === 'register'">用户名限 3 至 32 个英文字母、数字、下划线或连字符。</p>
        <p v-if="authMode === 'register'">密码需为 8～128 个 UTF-8 字节。</p>
        <p v-if="authError" role="alert">{{ authError }}</p>
        <p v-if="authNotice" role="status">{{ authNotice }}</p>
        <button type="submit" class="primary" :disabled="authBusy">
          {{ authMode === 'login' ? '登录' : '注册' }}
        </button>
        <button type="button" class="auth-switch" :disabled="authBusy" @click="switchAuthMode">
          {{ authMode === 'login' ? '创建账户' : '返回登录' }}
        </button>
      </form>
    </section>
  </main>
  <div v-else class="app">
    <header class="header">
      <button class="logo" @click="enterSection('队友招募')">
        BigWall <span>大墙</span>
      </button>

      <div class="header-right">
        <span class="tagline">校园队友招募社区</span>
        <button v-if="user" @click="enterSection('我的')">
          {{ user.nickname }}
        </button>
      </div>
    </header>

    <div class="workspace">
      <aside class="sidebar">
        <h3>功能区</h3>

        <button
          v-for="item in sections"
          :key="item"
          :class="{ active: section === item }"
          @click="enterSection(item)"
        >
          {{ item }}
        </button>

        <button
          v-if="isAdmin"
          :class="{ active: section === '审核管理' }"
          @click="enterSection('审核管理')"
        >
          审核管理
        </button>
      </aside>

      <main class="main">
        <!-- 队友招募 -->
        <template v-if="section === '队友招募'">

          <p v-if="initializing" class="empty" role="status">正在载入招募信息…</p>
          <div v-else-if="!page" class="empty">
            <button class="primary" @click="initialize">重试加载</button>
          </div>
          <template v-else>
            <div class="page-top">
              <div class="page-top-row">
                <h2>
                  {{
                    editingPost ? '修改招募信息' : page === 'publish'
                      ? (hasActivePosts ? '再次发布招募信息' : '首次发布招募信息')
                      : '信息浏览'
                  }}
                </h2>

                <button
                  v-if="page === 'browse' && user && !isAdmin"
                  class="primary"
                  @click="goPage('publish')"
                >
                  ＋ 再次发布
                </button>
                <button v-if="editingPost" class="link-btn" @click="cancelEdit">取消修改</button>
                <button v-else-if="page === 'publish' && hasActivePosts" class="link-btn"
                  @click="goPage('browse')">返回浏览</button>
              </div>
            </div>

            <div class="inner-layout">
              <!-- 赛事筛选 -->
              <aside class="competition-sidebar">
                <h3>赛事类型</h3>

                <button
                  v-for="c in competitions"
                  :key="c.id"
                  :class="{
                    active: editingPost ? editingPost.competition === c.name : competitionId === c.id,
                    occupied: page === 'publish' && isCompetitionOccupied(c)
                  }"
                  :disabled="busy || !!editingPost || (page === 'publish' && isCompetitionOccupied(c))"
                  @click="changeCompetition(c.id)"
                >
                  {{ c.name }}
                  <small
                    v-if="page === 'publish' && !editingPost && isCompetitionOccupied(c)"
                  >
                    · 已发布
                  </small>
                </button>

                <template v-if="page === 'publish' && !editingPost">
                  <button
                    class="custom-btn"
                    @click="showCustom = !showCustom"
                  >
                    ＋ 自定义赛事
                  </button>

                  <div v-if="showCustom" class="custom-form">
                    <input
                      v-model="customName"
                      placeholder="赛事名称"
                      maxlength="100"
                    />
                    <button
                      class="primary"
                      :disabled="busy"
                      @click="submitCompetition"
                    >
                      提交审核
                    </button>
                  </div>
                </template>
              </aside>

              <div class="content">
                <!-- 发布表单 -->
                <template v-if="page === 'publish'">
                  <div class="tabs">
                    <button
                      :class="{ selected: mode === 'team' }"
                      @click="mode = 'team'"
                    >
                      找队伍
                    </button>

                    <button
                      :class="{ selected: mode === 'member' }"
                      @click="mode = 'member'"
                    >
                      找队员
                    </button>
                  </div>

                  <div class="panel">
                    <h2>
                      {{ mode === 'team' ? '寻找队伍' : '招募队员' }}
                    </h2>

                    <p class="muted" aria-live="polite">
                      {{ formCompetitionName }}
                    </p>

                    <div
                      v-if="!editingPost && !availableCompetitions.length"
                      class="empty"
                    >
                      当前所有赛事均已有有效发布。
                      可以撤回或删除旧帖，也可以申请新的赛事。
                    </div>

                    <label>招募标题</label>
                    <input
                      v-model="title"
                      maxlength="100"
                      placeholder="请输入招募标题"
                    />

                    <label>
                      {{ mode === 'team' ? '个人简介' : '团队简介' }}
                    </label>
                    <textarea
                      v-model="introduction"
                      maxlength="3000"
                      rows="5"
                      placeholder="介绍你的技能、经历或团队情况"
                    />

                    <label>期望与要求</label>
                    <textarea
                      v-model="expectation"
                      maxlength="3000"
                      rows="5"
                      placeholder="描述期望的队伍或队员"
                    />

                    <div class="privacy">
                      <span>允许其他用户通过站内信息联系我</span>
                      <input
                        v-model="contactAllowed"
                        type="checkbox"
                      />
                    </div>

                    <p class="muted">
                      提交后进入待审核状态，通过审核后公开展示。
                    </p>

                    <button
                      class="primary full"
                      :disabled="busy || (!editingPost && !currentCompetition)"
                      @click="submitPost"
                    >
                      {{ editingPost ? '重新提交审核' : '提交人工审核' }}
                    </button>
                  </div>
                </template>

                <!-- 浏览页面 -->
                <template v-else>
                  <div class="tabs">
                    <button
                      :class="{ selected: browseMode === 'teams' }"
                      @click="browseMode = 'teams'"
                    >
                      队伍
                    </button>

                    <button
                      :class="{ selected: browseMode === 'players' }"
                      @click="browseMode = 'players'"
                    >
                      队友
                    </button>
                  </div>

                  <div class="browse-heading">
                    <h2>
                      {{ browseMode === 'teams' ? '队伍信息' : '队友信息' }}
                    </h2>
                    <span>
                      赛事：{{ currentCompetition?.name || '暂无' }}
                      · 仅展示审核通过的帖子
                    </span>
                  </div>

                  <div class="browse-grid">
                    <button
                      v-for="post in filteredPosts"
                      :key="post.id"
                      class="browse-card"
                      @click="openPost(post)"
                    >
                      <div class="card-head">
                        <span class="card-category">
                          {{ post.type === 'member' ? '找队员' : '找队伍' }}
                        </span>
                        <span class="verified">已审核</span>
                      </div>

                      <h3>{{ post.title }}</h3>
                      <p class="card-text">{{ post.introduction }}</p>

                      <div class="card-footer">
                        <span>发布者：{{ post.author }}</span>
                        <span>查看详情 →</span>
                      </div>
                    </button>
                  </div>

                  <p v-if="!filteredPosts.length" class="empty">
                    当前赛事暂无对应招募信息。
                  </p>
                </template>
              </div>
            </div>
          </template>
        </template>

        <!-- 个人中心 -->
        <section v-else-if="section === '我的'" class="my-page">
          <h1>个人中心</h1>

          <template v-if="user">
            <div class="tabs">
              <button :class="{ selected: myTab === 'account' }" @click="myTab = 'account'">账户信息</button>
              <button :class="{ selected: myTab === 'contacts' }" @click="openMyTab('contacts')">收到的联系</button>
              <button :class="{ selected: myTab === 'posts' }" @click="openMyTab('posts')">我的发布</button>
            </div>

            <div class="panel">
              <template v-if="myTab === 'account'">
                <p>{{ user.username }}</p>

                <label>昵称</label>
                <input v-model="profile.nickname" maxlength="30" />

                <label>个人简介</label>
                <textarea v-model="profile.bio" rows="4" maxlength="500" />

                <button class="primary spaced" @click="saveProfile">
                  保存
                </button>

                <button class="danger-outline spaced" @click="signOut">
                  退出登录
                </button>
              </template>

              <template v-else-if="myTab === 'contacts'">
                <article
                  v-for="c in contacts"
                  :key="c.id"
                  class="record"
                >
                  <h3>{{ c.sender_name }}</h3>
                  <p>{{ c.post_title }}</p>
                  <p class="long-text">{{ c.content }}</p>
                  <small>{{ dateText(c.created_at) }}</small>
                </article>

                <p v-if="!contacts.length" class="empty">
                  暂无联系信息
                </p>
              </template>

              <template v-else>
                <article
                  v-for="post in myPosts"
                  :key="post.id"
                  class="record"
                >
                  <div class="record-head">
                    <h3>{{ post.title }}</h3>
                    <span class="status" :class="post.status">
                      {{ statusText(post.status) }}
                    </span>
                  </div>

                  <p class="muted">
                    {{ post.competition }}
                    · {{ post.type === 'member' ? '找队员' : '找队伍' }}
                    · {{ dateText(post.created_at) }}
                  </p>

                  <p>{{ post.introduction }}</p>

                  <div v-if="post.status !== 'deleted'" class="actions">
                    <button v-if="post.status === 'rejected'" class="primary" :disabled="busy"
                      @click="startEditing(post)">修改后重新提交</button>
                    <button
                      class="danger-outline"
                      :disabled="busy"
                      v-if="isActivePost(post)"
                      @click="withdrawPost(post.id)"
                    >
                      撤回
                    </button>

                    <button
                      class="danger-outline"
                      :disabled="busy"
                      @click="deletePost(post.id)"
                    >
                      删除
                    </button>
                  </div>
                </article>

                <p v-if="!myPosts.length" class="empty">
                  暂无发布记录
                </p>
              </template>
            </div>

            <div class="panel extra-panel">
              <h2>我的自定义赛事申请</h2>
              <p v-if="!myRequests.length" class="empty">暂无赛事申请</p>

              <article
                v-for="r in myRequests"
                :key="r.id"
                class="record"
              >
                {{ r.name }} · {{ statusText(r.status) }}
              </article>
            </div>
          </template>

        </section>

        <!-- 管理员审核 -->
        <section
          v-else-if="section === '审核管理' && isAdmin"
          class="my-page"
        >
          <h1>人工审核管理</h1>

          <div class="tabs">
            <button :class="{ selected: adminTab === 'posts' }" @click="adminTab = 'posts'">
              招募审核（{{ reviewPosts.length }}）
            </button>
            <button :class="{ selected: adminTab === 'competitions' }" @click="adminTab = 'competitions'">
              赛事审核（{{ reviewCompetitions.length }}）
            </button>
          </div>

          <div v-if="adminTab === 'posts'" class="admin-layout">
            <aside class="competition-sidebar">
              <h3>赛事类型</h3>

              <button
                :class="{ active: adminCompetitionFilter === 'all' }"
                @click="adminCompetitionFilter = 'all'"
              >
                全部待审核
              </button>

              <button
                v-for="name in reviewCompetitionNames"
                :key="name"
                :class="{ active: adminCompetitionFilter === name }"
                @click="adminCompetitionFilter = name"
              >
                {{ name }}
              </button>
            </aside>

            <div class="content">
              <div class="browse-grid">
                <button
                  v-for="post in filteredReviewPosts"
                  :key="post.id"
                  class="browse-card"
                  @click="selectedReviewPost = post"
                >
                  <div class="card-head">
                    <span>{{ post.type === 'member' ? '找队员' : '找队伍' }}</span>
                    <span class="pending-marker">☆ 待审核</span>
                  </div>

                  <h3>{{ post.title }}</h3>
                  <p class="card-text">{{ post.introduction }}</p>
                  <p class="muted">
                    {{ post.competition }} · {{ post.author }}
                  </p>
                </button>
              </div>

              <p v-if="!filteredReviewPosts.length" class="empty">
                当前没有待审核的帖子
              </p>
            </div>
          </div>

          <div v-else class="panel">
            <p v-if="!reviewCompetitions.length" class="empty">暂无待审核的赛事</p>
            <article
              v-for="r in reviewCompetitions"
              :key="r.id"
              class="record"
            >
              <h3>{{ r.name }}</h3>
              <p>申请者：{{ r.author }}</p>

              <div class="actions">
                <button
                  class="primary"
                  :disabled="busy"
                  @click="reviewCompetition(r.id, 'approved')"
                >
                  通过
                </button>

                <button
                  class="danger-outline"
                  :disabled="busy"
                  @click="reviewCompetition(r.id, 'rejected')"
                >
                  打回
                </button>
              </div>
            </article>
          </div>
        </section>

        <section v-else class="placeholder">
          <h2>{{ section }}</h2>
          <p>该栏目后续开发</p>
        </section>
      </main>
    </div>

    <!-- 管理员展开待审核帖子 -->
    <div
      v-if="selectedReviewPost && isAdmin"
      class="modal-backdrop"
      @click.self="selectedReviewPost = null"
    >
      <div class="modal" role="dialog" aria-modal="true" aria-label="帖子详情">
        <button
          class="modal-close"
          @click="selectedReviewPost = null"
        >×</button>

        <p class="pending-marker">☆ 待审核</p>
        <h2>{{ selectedReviewPost.title }}</h2>

        <p>{{ selectedReviewPost.competition }}</p>
        <p v-if="!selectedReviewPost.competition_id">赛事类型尚未通过审核。</p>
        <p>
          {{ selectedReviewPost.type === 'member' ? '找队员' : '找队伍' }}
        </p>

        <h3>帖子内容</h3>
        <p class="long-text">{{ selectedReviewPost.introduction }}</p>

        <h3>期望与要求</h3>
        <p class="long-text">{{ selectedReviewPost.expectation }}</p>

        <div class="actions">
          <button
            class="primary"
            :disabled="busy || !selectedReviewPost.competition_id"
            @click="reviewPost(selectedReviewPost.id, 'approved')"
          >通过</button>

          <button
            class="danger-outline"
            :disabled="busy"
            @click="reviewPost(selectedReviewPost.id, 'rejected')"
          >打回</button>
        </div>
      </div>
    </div>

    <!-- 普通用户帖子详情 -->
    <div
      v-if="selectedPost"
      class="modal-backdrop"
      @click.self="selectedPost = null"
    >
      <div class="modal" role="dialog" aria-modal="true" aria-label="帖子详情">
        <button class="modal-close" @click="selectedPost = null">×</button>

        <h2>{{ selectedPost.title }}</h2>
        <p>{{ selectedPost.competition }}</p>

        <h3>详细介绍</h3>
        <p class="long-text">{{ selectedPost.introduction }}</p>

        <h3>招募要求</h3>
        <p class="long-text">{{ selectedPost.expectation }}</p>

        <template v-if="selectedPost.contact_allowed && selectedPost.author_id !== user.id">
          <textarea
            v-model="contactText"
            rows="4"
            maxlength="1000"
            placeholder="向发布者发送站内联系信息"
          />

          <button
            class="primary spaced"
            :disabled="busy || !contactText.trim()"
            @click="sendContact"
          >
            发送联系
          </button>
        </template>
      </div>
    </div>

    <div
      v-if="notice"
      class="toast"
      :class="{ error }"
      role="status"
    >
      {{ notice }}
      <button @click="clearNotice">×</button>
    </div>
  </div>
</template>

<style scoped>
.auth-screen {
  display: grid;
  min-height: 100vh;
  place-items: center;
  padding: 1.5rem;
  background: #f4f6fa;
  color: #18253a;
}

.auth-card {
  width: min(100%, 26.25rem);
  padding: 2rem;
  border-radius: 1rem;
  background: #fff;
  box-shadow: 0 0.75rem 2.25rem #18253a18;
}

.auth-card form {
  display: grid;
  gap: 0.75rem;
  margin-top: 1rem;
}

.auth-card input {
  width: 100%;
  padding: 0.625rem 0.75rem;
  border: 1px solid #8c9ab0;
  border-radius: 0.375rem;
  font: inherit;
}

.auth-switch {
  border: 0;
  background: none;
  color: #2454aa;
  cursor: pointer;
}

.auth-card [role="alert"] {
  color: #a62323;
}

/* ========================
   基础样式
======================== */

* {
  box-sizing: border-box;
}

.long-text, .record, .card-text { overflow-wrap: anywhere; }

.app {
  min-height: 100vh;
  background: #f5f7fb;
  color: #1f2937;
  font-family: Arial, "Microsoft YaHei", sans-serif;
}

button {
  cursor: pointer;
  font: inherit;
}

button:disabled {
  opacity: 0.5;
  cursor: not-allowed;
}

.header {
  min-height: 4.75rem;
  background: #fff;
  border-bottom: 1px solid #e5e7eb;
  display: flex;
  align-items: center;
  justify-content: space-between;
  padding: 0 2rem;
}

.logo {
  border: 0;
  background: transparent;
  color: #2563eb;
  font-size: 1.875rem;
  font-weight: 800;
}

.logo span {
  color: #374151;
  font-size: 1.0625rem;
}

.header-right {
  display: flex;
  align-items: center;
  gap: 1.25rem;
  flex-wrap: wrap;
  justify-content: flex-end;
}

.tagline,
.muted {
  color: #6b7280;
}

.workspace {
  display: grid;
  grid-template-columns: min(13.75rem, 23vw) minmax(0, 1fr);
  min-height: calc(100vh - 4.75rem);
}

.sidebar,
.competition-sidebar {
  background: white;
  padding: 1.5rem 0.875rem;
  border-right: 1px solid #e5e7eb;
}

.sidebar h3,
.competition-sidebar h3 {
  color: #6b7280;
  font-size: 0.9375rem;
}

.sidebar button,
.competition-sidebar button {
  display: block;
  width: 100%;
  padding: 0.875rem;
  margin: 0.375rem 0;
  text-align: left;
  border: 0;
  border-radius: 0.5rem;
  background: transparent;
}

.sidebar button.active,
.competition-sidebar button.active {
  background: #eff6ff;
  color: #2563eb;
  font-weight: 700;
}

.competition-sidebar button.occupied {
  background: #f3f4f6;
  color: #9ca3af;
}

.main {
  min-width: 0;
}

.home {
  max-width: 68.75rem;
  padding: 5rem 1.5rem;
  margin: auto;
  text-align: center;
}

.entry-grid {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 2.25rem;
  margin-top: 3.4375rem;
}

.entry-card {
  display: flex;
  min-height: 14.375rem;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: 1.125rem;
  background: #fff;
  border: 1px solid #e5e7eb;
  border-radius: 1rem;
}

.entry-card strong {
  font-size: 1.5625rem;
}

.page-top {
  padding: 1.25rem 2rem;
  background: white;
  border-bottom: 1px solid #e5e7eb;
}

.page-top-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
}

.inner-layout,
.admin-layout {
  display: grid;
  grid-template-columns: min(15rem, 25vw) minmax(0, 1fr);
}

.content {
  padding: 2rem;
  min-width: 0;
}

.tabs {
  display: flex;
  gap: 0.875rem;
  margin-bottom: 1.5rem;
}

.tabs button {
  flex: 1;
  padding: 0.9375rem;
  border: 1px solid #e5e7eb;
  border-radius: 0.625rem;
  background: white;
}

.tabs button.selected {
  background: #eff6ff;
  border-color: #2563eb;
  color: #2563eb;
}

.panel {
  max-width: 56.25rem;
  margin: auto;
  padding: 2rem;
  background: white;
  border: 1px solid #e5e7eb;
  border-radius: 0.875rem;
}

label {
  display: block;
  margin: 1.25rem 0 0.625rem;
  font-weight: 600;
}

input:not([type="checkbox"]),
textarea {
  width: 100%;
  box-sizing: border-box;
  padding: 0.75rem;
  border: 1px solid #d1d5db;
  border-radius: 0.5rem;
  font: inherit;
}

textarea {
  resize: vertical;
  line-height: 1.7;
}

.primary {
  border: 0;
  background: #2563eb;
  color: white;
  padding: 0.75rem 1.125rem;
  border-radius: 0.5rem;
}

.full {
  width: 100%;
}

.spaced {
  margin-top: 1.5rem;
}

.danger-outline {
  background: white;
  color: #dc2626;
  border: 1px solid #ef4444;
  padding: 0.625rem 1rem;
  border-radius: 0.5rem;
}

.link-btn {
  background: transparent;
  border: 0;
  color: #2563eb;
  padding: 0.625rem;
}

.privacy {
  display: flex;
  justify-content: space-between;
  align-items: center;
  margin: 1.5rem 0;
}

.privacy input {
  width: 1.25rem;
  height: 1.25rem;
}

.browse-heading {
  margin-bottom: 1.25rem;
  display: flex;
  justify-content: space-between;
  align-items: center;
}

.browse-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 1.5rem;
}

.browse-card {
  min-height: 15rem;
  display: flex;
  flex-direction: column;
  text-align: left;
  padding: 1.5rem;
  border: 1px solid #dbe3ed;
  border-radius: 0.875rem;
  background: white;
}

.browse-card:hover {
  border-color: #2563eb;
  box-shadow: 0 0.3125rem 1.125rem #2563eb20;
}

.card-head,
.card-footer,
.record-head {
  display: flex;
  justify-content: space-between;
  gap: 0.625rem;
}

.browse-card h3 {
  margin: 1.25rem 0 0.625rem;
  font-size: 1.25rem;
}

.card-text {
  color: #64748b;
  line-height: 1.7;
  overflow: hidden;
  display: -webkit-box;
  -webkit-box-orient: vertical;
  -webkit-line-clamp: 4;
  line-clamp: 4;
}

.card-footer {
  margin-top: auto;
  padding-top: 1.25rem;
  color: #64748b;
  font-size: 0.8125rem;
}

.card-category {
  color: #2563eb;
}

.verified {
  color: #15803d;
  font-size: 0.8125rem;
}

.pending-marker {
  color: #b45309;
  font-weight: 700;
}

.narrow-page {
  max-width: 34.375rem;
  padding: 1.5rem;
  margin: 3.75rem auto;
}

.my-page {
  padding: 2.25rem;
  max-width: 71.875rem;
  margin: auto;
}

.record {
  padding: 1.375rem 0;
  border-top: 1px solid #e5e7eb;
}

.actions {
  display: flex;
  gap: 0.75rem;
  margin-top: 1.25rem;
}

.extra-panel {
  margin-top: 1.5rem;
}

.empty {
  padding: 2.8125rem 0.625rem;
  color: #94a3b8;
  text-align: center;
}

.long-text {
  white-space: pre-wrap;
  overflow-wrap: anywhere;
  line-height: 1.8;
}

.modal-backdrop {
  position: fixed;
  inset: 0;
  z-index: 40;
  background: #0009;
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 1rem;
}

.modal {
  position: relative;
  width: 100%;
  max-width: 42.5rem;
  max-height: 90vh;
  overflow-y: auto;
  background: white;
  padding: 1.875rem;
  border-radius: 0.875rem;
}

.modal-close {
  position: absolute;
  top: 0.625rem;
  right: 0.875rem;
  background: transparent;
  border: 0;
  font-size: 1.875rem;
}

.toast {
  position: fixed;
  z-index: 50;
  right: 1.5rem;
  bottom: 1.5rem;
  padding: 1rem 1.25rem;
  border-radius: 0.625rem;
  background: #eff6ff;
  color: #1d4ed8;
}

.toast.error {
  background: #fee2e2;
  color: #991b1b;
}

.custom-form {
  padding: 0.625rem;
}

.custom-form .primary {
  margin-top: 0.625rem;
  width: 100%;
}

.placeholder {
  text-align: center;
  padding: 6.25rem 1.5rem;
}

@media (max-width: 900px) {
  .workspace {
    grid-template-columns: min(10.625rem, 23vw) minmax(0, 1fr);
  }

  .inner-layout,
  .admin-layout {
    grid-template-columns: min(11.25rem, 25vw) minmax(0, 1fr);
  }

  .content {
    padding: 1.125rem;
  }
}

@media (max-width: 750px) {
  .workspace,
  .inner-layout,
  .admin-layout {
    grid-template-columns: 1fr;
  }

  .entry-grid,
  .browse-grid {
    grid-template-columns: 1fr;
  }

  .sidebar,
  .competition-sidebar {
    border-right: 0;
    border-bottom: 1px solid #e5e7eb;
  }

  .sidebar button,
  .competition-sidebar button {
    width: auto;
    display: inline-block;
  }

  .my-page,
  .content {
    padding: 0.5rem;
  }

  .page-top,
  .panel,
  .auth-card,
  .modal {
    padding: 0.75rem;
  }

  .header {
    padding: 0 1rem;
  }

  .tagline {
    display: none;
  }
}
.page-top-row,
.tabs,
.actions,
.browse-heading,
.card-head,
.card-footer,
.record-head {
  flex-wrap: wrap;
}

.toast {
  max-width: calc(100vw - 1.5rem);
  overflow-wrap: anywhere;
}

.privacy {
  gap: 0.5rem;
}

.privacy input {
  flex-shrink: 0;
}
</style>
